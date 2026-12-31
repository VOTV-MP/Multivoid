// coop/session/player_handshake_prefs.cpp -- the live display-pref change family of the
// player_handshake module: SkinChange, NameplateChange, NickColorChange and NickChange. One shared shape
// per family member: AnnounceLocal* for the local player's mid-session change (client to host,
// host to all), plus Handle* -- on the host a forgery guard, then a changed value applied (stored
// and re-sent to the other clients; for a plate the ask is stored and ConformPlate, here too, decides
// what is drawn) at the kind's pace, the newest kept past it and applied by
// TickPrefs; on a client a host-only sender and a store. The AT-JOIN state of each pref rides
// the Join and PlayerJoined payloads built by player_handshake.cpp; this file is the
// LIVE-CHANGE wire only. NickChange is a client's ask alone: the host answers it on the roster
// row, since the name it gives out may not be the one asked for.
//
// The shared internals -- the skin record's store -- come through
// player_handshake_detail.h, and the public API stays in
// include/coop/session/player_handshake.h: one namespace, two translation units.

#include "coop/session/player_handshake.h"

#include "player_handshake_detail.h"  // co-located private header (src tree, not include/)

#include "coop/comms/chat_feed.h"
#include "coop/notice/hint_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/moderation/mute.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/latest_wins.h"
#include "coop/net/net_clock.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/moderation/seen_players.h"
#include "coop/net/skin_record.h"
#include "coop/permissions/grants_core.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "coop/player/nickname_arbiter.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_label.h"
#include "coop/player/skin_registry.h"
#include "coop/session/player_prefs_wire.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::player_handshake {

namespace pw = coop::player_prefs_wire;

// The builders are shared through player_handshake_detail.h: the boot selftest runs each one's bytes through its
// receive check.

// [u8 slot][skin record] -- the SkinChange wire form; the host re-emits the same form
// after its forgery guard.
std::vector<uint8_t> BuildSkinChangePayload(uint8_t slot, const net::SkinRecord& record) {
    std::vector<uint8_t> out{slot};
    net::AppendSkinRecord(out, record);
    return out;
}

// [u8 slot][u8 visible] -- the NameplateChange wire form; the host re-emits it after its guard.
std::vector<uint8_t> BuildNameplateChangePayload(uint8_t slot, bool visible) {
    return { slot, static_cast<uint8_t>(visible ? 1 : 0) };
}

// [u8 slot][u8 has][u8 r][u8 g][u8 b] -- the NickColorChange wire form; the host re-emits it
// after its guard.
std::vector<uint8_t> BuildNickColorChangePayload(uint8_t slot, uint32_t packed) {
    return { slot, static_cast<uint8_t>(coop::nick_color::IsCustom(packed) ? 1 : 0),
             coop::nick_color::R(packed), coop::nick_color::G(packed),
             coop::nick_color::B(packed) };
}

// [u8 slot][u8 len][UTF-8 name] -- the NickChange wire form, the name capped on a character boundary.
std::vector<uint8_t> BuildNickChangePayload(uint8_t slot, const std::wstring& nick) {
    const std::string name = coop::text::CapUtf8Bytes(coop::text::ToUtf8(nick), coop::text::kNickMaxBytes);
    std::vector<uint8_t> out{slot, static_cast<uint8_t>(name.size())};
    out.insert(out.end(), name.begin(), name.end());
    return out;
}

namespace {

// The name a record says its player wears.
std::string Worn(const net::SkinRecord& record) {
    return net::WornName(record, &coop::skins::BackupName, &coop::skins::HostSkinName);
}

// The "<nick> changed skin to <skin>" line: something a PEER did. Said when the worn name changed; a new backup behind
// the same worn name changes bodies alone. The skin is named as a player reads it (coop/player/skin_label). Whether the line
// shows, and where, is the player's row and the host's chat.skin_changes (coop/notice/hint_feed, Ghezra/Multivoid issue 56);
// the skin itself changes either way.
void PushSkinChangedLine(uint8_t describedSlot, const std::string& skin) {
    const std::string nickUtf8 = coop::chat_feed::ToUtf8(NicknameForSlot(describedSlot));
    char line[256];
    if (l10n::Fmt(line, sizeof(line), l10n::T("%1$s changed skin to %2$s"), nickUtf8.c_str(),
                  coop::skin_label::Of(skin).c_str()) >= 0)
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Skin);
}

// The family's kinds, in the order of every per-kind column below: [0] skin, [1] plate, [2] colour, [3] name. The last
// refusal log is the roster row's (RefuseRosterRow).
enum Fam { kSkin = 0, kPlate = 1, kColor = 2, kNick = 3, kFamKinds = 4, kRow = 4 };

// Host: the changes of each kind applied for a slot's occupant (PrefApplies), the sender's changes refused
// (PrefRefusals) and the refusals answered with the host's value (PrefAnswers).
coop::roster_ledger::PerSlotState<std::array<uint32_t, kFamKinds>> g_prefApplies;
coop::roster_ledger::PerSlotState<std::array<uint32_t, kFamKinds>> g_prefRefused;
coop::roster_ledger::PerSlotState<std::array<uint32_t, kFamKinds>> g_prefAnswered;
// Host: the pace of the answers, per sender and kind (AnswerSender).
coop::roster_ledger::PerSlotState<std::array<net::IntentBucket, kFamKinds>> g_answerBucket;

// Host: re-send a slot's change to every other ready client, the originator excluded.
void ResendToOthers(net::Session& session, uint8_t slot, net::ReliableKind kind,
                    const std::vector<uint8_t>& p) {
    for (int x = 1; x < net::kMaxPeers; ++x) {
        if (x == slot) continue;
        if (!session.IsSlotReady(x)) continue;
        session.SendReliableToSlot(x, kind, p.data(), static_cast<int>(p.size()));
    }
}

// A peer's changed record taken: stored, and its line said when the worn name moved with it.
void TakeSkinRecord(uint8_t slot, const net::SkinRecord& record) {
    const bool wornChanged = Worn(coop::roster_ledger::Get(slot).record) != Worn(record);
    StoreSkinForSlot(slot, record);
    if (wornChanged) PushSkinChangedLine(slot, Worn(record));
}

// Host: one client's change applied -- taken, and re-sent to the others as it came.
void ApplySkinChange(net::Session& session, uint8_t slot, const net::SkinRecord& record) {
    TakeSkinRecord(slot, record);
    ResendToOthers(session, slot, net::ReliableKind::SkinChange, BuildSkinChangePayload(slot, record));
    ++g_prefApplies[slot][0];
}

void ApplyNameplateChange(net::Session& session, uint8_t slot, bool visible) {
    coop::nameplate::StoreAskedForSlot(slot, visible);
    ConformPlate(session, slot);
    ++g_prefApplies[slot][1];
}

void ApplyNickColorChange(net::Session& session, uint8_t slot, uint32_t packed) {
    coop::nick_color::StoreForSlot(slot, packed);
    ResendToOthers(session, slot, net::ReliableKind::NickColorChange,
                   BuildNickColorChangePayload(slot, packed));
    ++g_prefApplies[slot][2];
}

// Host: a client's new name given out as at its Join, stored and sent to everyone, the asker among them. An answer that is
// the name it already has is no rename.
void ApplyNickChange(net::Session& session, uint8_t slot, const std::wstring& asked) {
    const std::wstring was = coop::roster_ledger::Get(slot).nick;
    const std::wstring nick = coop::nickname_arbiter::Assign(slot, asked);
    if (nick == was) return;
    coop::roster_ledger::SetNick(slot, nick);
    if (RemotePlayer* p = coop::players::Registry::Get().Puppet(slot)) p->SetNickname(nick);
    SayRenamed(was, nick);
    AssertRosterRow(session, slot);
    coop::seen_players::TouchOnJoin(session, slot);  // the players' record finds it by its newest name
    ++g_prefApplies[slot][kNick];
}

// The budgets, each above the most an honest player sent in the archived logs. A skin's application puts a persistent
// line on every peer, so it borrows two of Source's chat numbers: tier 1's bucket size, 4, and tier 2's pace, one per
// 10 s (player.cpp:98-101). Source passes a line only while a tier stays above 1 after its spend (two from a full
// bucket) and adds a 0.66 s interval; here the bucket's four pass, and the newest skin is kept where Source drops.
// A rename puts such a line too and keeps the skin's pace. A plate's or a colour's application is a store and two sends: four at once, then one a second.
constexpr net::IntentBudget kSkinBudget{4.0f, 0.1f};
constexpr net::IntentBudget kPrefBudget{4.0f, 1.0f};

// Host: per slot and kind, the newest changed value and its pace; one struct, so both clear with the occupant.
struct PendingSkin  { net::SkinRecord value; net::LatestWins pace; };
struct PendingPlate { bool value = false; net::LatestWins pace; };
struct PendingColor { uint32_t value = 0; net::LatestWins pace; };
struct PendingNick  { std::wstring value; net::LatestWins pace; bool heldByMute = false; };
coop::roster_ledger::PerSlotState<PendingSkin>  g_pendingSkin;
coop::roster_ledger::PerSlotState<PendingPlate> g_pendingPlate;
coop::roster_ledger::PerSlotState<PendingColor> g_pendingColor;
coop::roster_ledger::PerSlotState<PendingNick>  g_pendingNick;

net::Session* g_nameSession = nullptr;  // the session a mute's end gives a held name to

// Host: `slot`'s newest name waits for the end of its mute. Its player is told as it begins to wait, at the pace of the
// lane's answers: a sender that drops the name and takes it again is not told each time.
void HoldName(net::Session& session, int slot) {
    PendingNick& pend = g_pendingNick[slot];
    pend.pace.Withdraw();
    if (pend.heldByMute) return;
    pend.heldByMute = true;
    if (g_answerBucket[slot][kNick].Take(kPrefBudget, net::NowMs())) coop::moderation::mute::TellNameHeld(session, slot);
}

// Host: a mute that begins holds a name still waiting for its token; one that ends offers the held name at the pace.
void OnNameMute(int slot, bool muted) {
    net::Session* const session = g_nameSession;
    if (!session || session->role() != net::Role::Host || slot < 1 || slot >= net::kMaxPeers) return;
    PendingNick& pend = g_pendingNick[slot];
    if (muted) {
        if (pend.pace.Owed() && coop::moderation::mute::GateName(*session, slot) == coop::moderation::mute::NameGate::Held)
            HoldName(*session, slot);
        return;
    }
    if (!pend.heldByMute) return;
    pend.heldByMute = false;
    if (pend.pace.Offer(kSkinBudget, net::NowMs())) ApplyNickChange(*session, static_cast<uint8_t>(slot), pend.value);
}

// The family's refusals, one log per kind and one for the roster row, each said at the first after a quiet spell and
// summed per window (coop/net/refusal_tally.h), so a sender at the edge's rate cannot make the log the cost.
net::RefusalTally g_refusals[kFamKinds + 1] = {
    net::RefusalTally{"player_handshake skin"}, net::RefusalTally{"player_handshake plate"},
    net::RefusalTally{"player_handshake colour"}, net::RefusalTally{"player_handshake name"},
    net::RefusalTally{"player_handshake roster row"}};

// What the checks run as: Exact, except the drill's red arm (dev.prefs_check_legacy), latched at the first read.
pw::Mode CheckMode() {
    static const bool legacy = coop::config::ResolveFlag(::coop::config_registry::rows::prefs_check_legacy);
    return legacy ? pw::Mode::Legacy : pw::Mode::Exact;
}

void Refuse(Fam fam, int sender, const char* why) {
    if (fam != kRow && sender >= 0 && sender < net::kMaxPeers) ++g_prefRefused[sender][fam];
    g_refusals[fam].Note(static_cast<uint8_t>(sender), why, net::RefusalTally::Clock::now());
}

// A refused change is answered to its sender with the host's value (CONTRIBUTING rule 1: a refused request is answered
// with the host's state): one packet of the same kind for the SENDER's own slot (a name: its roster row), so a client whose request was refused
// learns what the host holds. The client drops a packet about its own slot as an echo today; making it read this
// answer is the player-choice rows' later step, and until then the packet is the host's side of the contract.
// Paced by the lane's own budget per sender and kind, so a flood of malformed packets cannot make the host answer
// with a flood. Host only, and only to a client; a refusal on a client is a log line.
void AnswerSender(net::Session& session, Fam fam, int sender) {
    if (session.role() != net::Role::Host || sender < 1 || sender >= net::kMaxPeers) return;
    if (!g_answerBucket[sender][fam].Take(kPrefBudget, net::NowMs())) return;
    const uint8_t slot = static_cast<uint8_t>(sender);
    std::vector<uint8_t> p;
    net::ReliableKind kind = net::ReliableKind::NickColorChange;
    if (fam == kNick) {
        if (AssertRosterRowTo(session, sender, sender)) ++g_prefAnswered[sender][kNick];
        return;
    }
    if (fam == kSkin) {
        kind = net::ReliableKind::SkinChange;
        // Always answered with what the host holds: "nothing said" is a sender whose Join named no skin yet, a record
        // the frame check takes.
        p = BuildSkinChangePayload(slot, coop::roster_ledger::Get(sender).record);
    } else if (fam == kPlate) {
        kind = net::ReliableKind::NameplateChange;
        p = BuildNameplateChangePayload(slot, coop::nameplate::VisibleForSlot(sender));
    } else {
        p = BuildNickColorChangePayload(slot, coop::nick_color::PackedForSlot(sender));
    }
    if (session.SendReliableToSlot(sender, kind, p.data(), static_cast<int>(p.size())))
        ++g_prefAnswered[sender][fam];
}

void RefuseAndAnswer(net::Session& session, Fam fam, int sender, const char* why) {
    Refuse(fam, sender, why);
    AnswerSender(session, fam, sender);
}

}  // namespace

void SayRenamed(const std::wstring& was, const std::wstring& now) {
    char line[256];
    if (l10n::Fmt(line, sizeof(line), l10n::T("%1$s is now known as %2$s"), coop::chat_feed::ToUtf8(was).c_str(),
                  coop::chat_feed::ToUtf8(now).c_str()) >= 0)
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Notice);
}

void RefuseRosterRow(const char* why) {
    Refuse(kRow, 0, why);  // rows come from the host, slot 0
}

// Divergence: MTA's nametag is set by a server script alone (CStaticFunctionDefinitions.cpp:3527); here the
// player asks and the host's permission decides what is drawn.
void ConformPlate(net::Session& session, int slot) {
    UE_ASSERT_GAME_THREAD("ConformPlate");
    if (session.role() != net::Role::Host || slot < 1 || slot >= net::kMaxPeers) return;
    bool visible = coop::nameplate::AskedVisibleForSlot(slot);
    // [dev] The red arm of coop/dev/mute_drill: the plate is drawn as asked, whatever the permission says.
    static const bool red = coop::config::ResolveEnum(coop::config_registry::rows::mute_drill_red) == "plate";
    if (!visible && !red) {
        namespace grants = coop::permissions::grants;
        const grants::Entry& right = grants::kProjected[static_cast<size_t>(grants::Projected::PlateHide)];
        const std::string id = session.ProvedGuidForSlot(slot);
        visible = id.empty() || !coop::permissions::host::Allows(id, right.node, right.defaultGranted, false);
    }
    if (visible == coop::nameplate::VisibleForSlot(slot)) return;
    coop::nameplate::StoreVisibleForSlot(slot, visible);
    ResendToOthers(session, static_cast<uint8_t>(slot), net::ReliableKind::NameplateChange,
                   BuildNameplateChangePayload(static_cast<uint8_t>(slot), visible));
}

void TickPrefs(net::Session& session) {
    for (net::RefusalTally& log : g_refusals) log.Flush(net::RefusalTally::Clock::now());
    if (session.role() != net::Role::Host) return;
    uint64_t now = 0;  // read once, and only when a value is owed
    for (int slot = 1; slot < net::kMaxPeers; ++slot) {
        PendingSkin& skin = g_pendingSkin[slot];
        PendingPlate& plate = g_pendingPlate[slot];
        PendingColor& color = g_pendingColor[slot];
        PendingNick& nick = g_pendingNick[slot];
        if (!skin.pace.Owed() && !plate.pace.Owed() && !color.pace.Owed() && !nick.pace.Owed()) continue;
        if (now == 0) now = net::NowMs();
        const uint8_t s = static_cast<uint8_t>(slot);
        if (skin.pace.Due(kSkinBudget, now)) ApplySkinChange(session, s, skin.value);
        if (plate.pace.Due(kPrefBudget, now)) ApplyNameplateChange(session, s, plate.value);
        if (color.pace.Due(kPrefBudget, now)) ApplyNickColorChange(session, s, color.value);
        if (nick.pace.Due(kSkinBudget, now)) ApplyNickChange(session, s, nick.value);
    }
}

void ClearPrefRefusals() {
    for (net::RefusalTally& log : g_refusals) log.Clear();
}

pw::Mode PrefsCheckMode() { return CheckMode(); }

void WithdrawOwedPrefs(int slot) {
    if (slot < 1 || slot >= net::kMaxPeers) return;
    g_pendingSkin[slot].pace.Withdraw();
    g_pendingPlate[slot].pace.Withdraw();
    g_pendingColor[slot].pace.Withdraw();
    g_pendingNick[slot].pace.Withdraw();
    g_pendingNick[slot].heldByMute = false;
}

void InstallNameHold(net::Session* session) {
    g_nameSession = session;
    coop::roster_ledger::SubscribeMutedOnServer(&OnNameMute);
}

NameWait NameWaitsFor(int slot) {
    if (slot < 1 || slot >= net::kMaxPeers) return NameWait::Nothing;
    const PendingNick& pend = g_pendingNick[slot];
    return pend.heldByMute ? NameWait::Mute : pend.pace.Owed() ? NameWait::Pace : NameWait::Nothing;
}

namespace {
int FamOf(net::ReliableKind kind) {
    switch (kind) {
    case net::ReliableKind::SkinChange:      return kSkin;
    case net::ReliableKind::NameplateChange: return kPlate;
    case net::ReliableKind::NickColorChange: return kColor;
    case net::ReliableKind::NickChange:      return kNick;
    default:                                 return -1;
    }
}
}  // namespace

uint32_t PrefApplies(int slot, net::ReliableKind kind) {
    const int fam = FamOf(kind);
    return fam < 0 || slot < 0 || slot >= net::kMaxPeers ? 0 : g_prefApplies[slot][fam];
}

uint32_t PrefRefusals(int slot, net::ReliableKind kind) {
    const int fam = FamOf(kind);
    return fam < 0 || slot < 0 || slot >= net::kMaxPeers ? 0 : g_prefRefused[slot][fam];
}

uint32_t PrefAnswers(int slot, net::ReliableKind kind) {
    const int fam = FamOf(kind);
    return fam < 0 || slot < 0 || slot >= net::kMaxPeers ? 0 : g_prefAnswered[slot][fam];
}


void AnnounceLocalSkin(net::Session& session, const net::SkinRecord& record) {
    UE_ASSERT_GAME_THREAD("AnnounceLocalSkin");
    if (record == net::SkinRecord{}) return;
    const uint8_t selfSlot = coop::players::Registry::Get().LocalPeerId();
    if (selfSlot >= net::kMaxPeers) return;  // not in a session yet -- the Join will carry it
    const std::vector<uint8_t> p = BuildSkinChangePayload(selfSlot, record);
    if (session.role() == net::Role::Host) {
        for (int x = 1; x < net::kMaxPeers; ++x) {
            if (!session.IsSlotReady(x)) continue;
            session.SendReliableToSlot(x, net::ReliableKind::SkinChange,
                                       p.data(), static_cast<int>(p.size()));
        }
    } else {
        session.SendReliableToSlot(0, net::ReliableKind::SkinChange,
                                   p.data(), static_cast<int>(p.size()));
    }
    UE_LOGI("player_handshake: announced local skin '%s' (backup %u, slot %u)", Worn(record).c_str(),
            static_cast<unsigned>(record.backup), static_cast<unsigned>(selfSlot));
}

bool HandleSkinChange(net::Session& session,
                      const net::Session::ReliableMessage& msg) {
    UE_ASSERT_GAME_THREAD("ledger row skin (HandleSkinChange)");
    if (const char* why = pw::CheckSkin(msg.payload, msg.payloadLen, CheckMode())) {
        RefuseAndAnswer(session, kSkin, msg.senderPeerSlot, why);
        return true;
    }
    const uint8_t describedSlot = msg.payload[0];
    net::SkinRecord record;
    size_t used = 0;
    const pw::SkinVerdict verdict =
        pw::JudgeSkinRecord(msg.payload + 1, static_cast<size_t>(msg.payloadLen) - 1, &record, &used);
    if (verdict != pw::SkinVerdict::Good || record == net::SkinRecord{}) {
        RefuseAndAnswer(session, kSkin, msg.senderPeerSlot,
                        verdict == pw::SkinVerdict::FalseLayout ? "record malformed" : "record names no skin");
        return true;
    }
    record = pw::AsTaken(std::move(record), describedSlot);  // before it is stored or passed on

    if (session.role() == net::Role::Host) {
        // Forgery guard: a client may only change ITS OWN skin.
        if (msg.senderPeerSlot != describedSlot || describedSlot == 0) {
            RefuseAndAnswer(session, kSkin, msg.senderPeerSlot, "a slot not its own");
            return true;
        }
        // The newest value kept, applied at the budget's pace (coop/net/latest_wins.h); an unchanged one costs a compare.
        PendingSkin& pend = g_pendingSkin[describedSlot];
        if (record == coop::roster_ledger::Get(describedSlot).record) {
            pend.pace.Withdraw();
            return true;
        }
        pend.value = record;
        if (pend.pace.Offer(kSkinBudget, net::NowMs())) ApplySkinChange(session, describedSlot, record);
        return true;
    }

    // Client: only the host relays skin state.
    if (msg.senderPeerSlot != 0) {
        UE_LOGW("player_handshake: SkinChange from non-host senderPeerSlot=%d -- dropping",
                msg.senderPeerSlot);
        return true;
    }
    if (describedSlot == coop::players::Registry::Get().LocalPeerId()) return true;  // our own echo
    TakeSkinRecord(describedSlot, record);
    return true;
}

void AnnounceLocalNameplate(net::Session& session, bool visible) {
    UE_ASSERT_GAME_THREAD("AnnounceLocalNameplate");
    const uint8_t selfSlot = coop::players::Registry::Get().LocalPeerId();
    if (selfSlot >= net::kMaxPeers) return;  // not in a session yet -- the Join will carry it
    const std::vector<uint8_t> p = BuildNameplateChangePayload(selfSlot, visible);
    if (session.role() == net::Role::Host) {
        for (int x = 1; x < net::kMaxPeers; ++x) {
            if (!session.IsSlotReady(x)) continue;
            session.SendReliableToSlot(x, net::ReliableKind::NameplateChange,
                                       p.data(), static_cast<int>(p.size()));
        }
    } else {
        session.SendReliableToSlot(0, net::ReliableKind::NameplateChange,
                                   p.data(), static_cast<int>(p.size()));
    }
    UE_LOGI("player_handshake: announced local nameplate %s (slot %u)",
            visible ? "VISIBLE" : "HIDDEN", static_cast<unsigned>(selfSlot));
}

bool HandleNameplateChange(net::Session& session,
                           const net::Session::ReliableMessage& msg) {
    UE_ASSERT_GAME_THREAD("HandleNameplateChange");
    if (const char* why = pw::CheckNameplate(msg.payload, msg.payloadLen, CheckMode())) {
        RefuseAndAnswer(session, kPlate, msg.senderPeerSlot, why);
        return true;
    }
    const uint8_t describedSlot = msg.payload[0];
    const bool visible = msg.payload[1] != 0;

    if (session.role() == net::Role::Host) {
        // Forgery guard: a client may only toggle ITS OWN plate.
        if (msg.senderPeerSlot != describedSlot || describedSlot == 0) {
            RefuseAndAnswer(session, kPlate, msg.senderPeerSlot, "a slot not its own");
            return true;
        }
        PendingPlate& pend = g_pendingPlate[describedSlot];
        if (visible == coop::nameplate::AskedVisibleForSlot(describedSlot)) {
            pend.pace.Withdraw();
            return true;
        }
        pend.value = visible;
        if (pend.pace.Offer(kPrefBudget, net::NowMs())) ApplyNameplateChange(session, describedSlot, visible);
        return true;
    }

    // Client: only the host relays plate prefs.
    if (msg.senderPeerSlot != 0) {
        UE_LOGW("player_handshake: NameplateChange from non-host senderPeerSlot=%d -- dropping",
                msg.senderPeerSlot);
        return true;
    }
    if (describedSlot == coop::players::Registry::Get().LocalPeerId()) return true;  // our own echo
    coop::nameplate::StoreVisibleForSlot(describedSlot, visible);
    return true;
}

void AnnounceLocalNickColor(net::Session& session, uint32_t packed) {
    UE_ASSERT_GAME_THREAD("AnnounceLocalNickColor");
    const uint8_t selfSlot = coop::players::Registry::Get().LocalPeerId();
    if (selfSlot >= net::kMaxPeers) return;  // not in a session yet -- the Join will carry it
    const std::vector<uint8_t> p = BuildNickColorChangePayload(selfSlot, packed);
    if (session.role() == net::Role::Host) {
        for (int x = 1; x < net::kMaxPeers; ++x) {
            if (!session.IsSlotReady(x)) continue;
            session.SendReliableToSlot(x, net::ReliableKind::NickColorChange,
                                       p.data(), static_cast<int>(p.size()));
        }
    } else {
        session.SendReliableToSlot(0, net::ReliableKind::NickColorChange,
                                   p.data(), static_cast<int>(p.size()));
    }
    UE_LOGI("player_handshake: announced local nick color %s (slot %u)",
            coop::nick_color::IsCustom(packed) ? "CUSTOM" : "DEFAULT",
            static_cast<unsigned>(selfSlot));
}

bool HandleNickColorChange(net::Session& session,
                           const net::Session::ReliableMessage& msg) {
    UE_ASSERT_GAME_THREAD("HandleNickColorChange");
    if (const char* why = pw::CheckNickColor(msg.payload, msg.payloadLen, CheckMode())) {
        RefuseAndAnswer(session, kColor, msg.senderPeerSlot, why);
        return true;
    }
    const uint8_t describedSlot = msg.payload[0];
    const uint32_t packed = msg.payload[1] != 0
        ? coop::nick_color::Pack(msg.payload[2], msg.payload[3], msg.payload[4])
        : 0u;

    if (session.role() == net::Role::Host) {
        // Forgery guard: a client may only color ITS OWN nick.
        if (msg.senderPeerSlot != describedSlot || describedSlot == 0) {
            RefuseAndAnswer(session, kColor, msg.senderPeerSlot, "a slot not its own");
            return true;
        }
        PendingColor& pend = g_pendingColor[describedSlot];
        if (packed == coop::nick_color::PackedForSlot(describedSlot)) {
            pend.pace.Withdraw();
            return true;
        }
        pend.value = packed;
        if (pend.pace.Offer(kPrefBudget, net::NowMs())) ApplyNickColorChange(session, describedSlot, packed);
        return true;
    }

    // Client: only the host relays color prefs.
    if (msg.senderPeerSlot != 0) {
        UE_LOGW("player_handshake: NickColorChange from non-host senderPeerSlot=%d -- dropping",
                msg.senderPeerSlot);
        return true;
    }
    if (describedSlot == coop::players::Registry::Get().LocalPeerId()) return true;  // our own echo
    coop::nick_color::StoreForSlot(describedSlot, packed);
    return true;
}

void AskNickOfHost(net::Session& session, const std::wstring& nick) {
    UE_ASSERT_GAME_THREAD("AskNickOfHost");
    const uint8_t selfSlot = coop::players::Registry::Get().LocalPeerId();
    if (selfSlot >= net::kMaxPeers) return;  // no slot yet -- the Join carries the newest request
    const std::vector<uint8_t> p = BuildNickChangePayload(selfSlot, nick);
    const bool sent = session.SendReliableToSlot(0, net::ReliableKind::NickChange, p.data(), static_cast<int>(p.size()));
    UE_LOGI("player_handshake: asked the host for the name '%s' (slot %u)%s", ue_wrap::log::Name(nick).c_str(),
            static_cast<unsigned>(selfSlot), sent ? "" : " -- NOT SENT");
}

bool HandleNickChange(net::Session& session, const net::Session::ReliableMessage& msg) {
    UE_ASSERT_GAME_THREAD("ledger row nick (HandleNickChange)");
    if (session.role() != net::Role::Host) {
        UE_LOGW("player_handshake: NickChange on a client (senderPeerSlot=%d) -- dropping", msg.senderPeerSlot);
        return true;
    }
    if (const char* why = pw::CheckNick(msg.payload, msg.payloadLen, CheckMode())) {
        RefuseAndAnswer(session, kNick, msg.senderPeerSlot, why);
        return true;
    }
    const uint8_t describedSlot = msg.payload[0];
    // Forgery guard: a client may only change ITS OWN name.
    if (msg.senderPeerSlot != describedSlot || describedSlot == 0) {
        RefuseAndAnswer(session, kNick, msg.senderPeerSlot, "a slot not its own");
        return true;
    }
    // Its Join, which carries its newest request and passes the version gate, names it first.
    const std::wstring& held = coop::roster_ledger::Get(describedSlot).nick;
    if (held.empty()) {
        RefuseAndAnswer(session, kNick, msg.senderPeerSlot, "before its Join");
        return true;
    }
    // Strict, and judged before the sanitizer, which would read refused text as the default name. The smaller length is the
    // red arm's: the exact check has the two equal.
    const size_t len = std::min<size_t>(msg.payload[1], static_cast<size_t>(msg.payloadLen) - 2);
    std::wstring text;  // the refusal's line is the tally's, so a bad packet costs no log line of its own
    if (!coop::text::FromUtf8Strict(reinterpret_cast<const char*>(msg.payload + 2), len, &text) || text.empty()) {
        RefuseAndAnswer(session, kNick, msg.senderPeerSlot, "text");
        return true;
    }
    const std::wstring asked = SanitizeNickname(text);
    PendingNick& pend = g_pendingNick[describedSlot];
    if (asked == held) {
        pend.pace.Withdraw();
        pend.heldByMute = false;
        return true;
    }
    // MTA lets a muted player rename (CConsoleCommands.cpp, Nick has no mute check). We differ: a name is free text on
    // every screen, and a mute here stops what the player writes for the others.
    const coop::moderation::mute::NameGate gate = coop::moderation::mute::GateName(session, describedSlot);
    if (gate == coop::moderation::mute::NameGate::Refused) {
        RefuseAndAnswer(session, kNick, msg.senderPeerSlot, "no proved id while a mute is on");
        return true;
    }
    pend.value = asked;
    if (gate == coop::moderation::mute::NameGate::Held) {
        HoldName(session, describedSlot);
        return true;
    }
    if (pend.pace.Offer(kSkinBudget, net::NowMs())) ApplyNickChange(session, describedSlot, asked);
    return true;
}

}  // namespace coop::player_handshake
