// coop/session/player_handshake_prefs.cpp -- the live display-pref change family of the
// player_handshake module: SkinChange, NameplateChange and NickColorChange. One shared shape
// per family member: AnnounceLocal* for the local player's mid-session change (client to host,
// host to all), plus Handle* -- on the host a forgery guard, then a changed value applied (stored
// and re-sent to the other clients; for a plate the ask is stored and ConformPlate, here too, decides
// what is drawn) at the kind's pace, the newest kept past it and applied by
// TickPrefs; on a client a host-only sender and a store. The AT-JOIN state of each pref rides
// the Join and PlayerJoined payloads built by player_handshake.cpp; this file is the
// LIVE-CHANGE wire only.
//
// The shared internals -- the skin side-table store and the skin field parser -- come through
// player_handshake_detail.h, and the public API stays in
// include/coop/session/player_handshake.h: one namespace, two translation units.

#include "coop/session/player_handshake.h"

#include "player_handshake_detail.h"  // co-located private header (src tree, not include/)

#include "coop/comms/chat_feed.h"
#include "coop/notice/hint_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/latest_wins.h"
#include "coop/net/net_clock.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/permissions/grants_core.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "coop/session/player_prefs_wire.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::player_handshake {

namespace pw = coop::player_prefs_wire;

// The three builders are shared through player_handshake_detail.h: the boot selftest runs each one's bytes through its
// receive check.

// [u8 slot][u8 len][name ASCII] -- the SkinChange wire form; the host re-emits the same form
// after its forgery guard.
std::vector<uint8_t> BuildSkinChangePayload(uint8_t slot, const std::string& name) {
    std::vector<uint8_t> out;
    const uint8_t len = static_cast<uint8_t>(name.size() > pw::kMaxSkinNameBytes ? pw::kMaxSkinNameBytes : name.size());
    out.reserve(2 + len);
    out.push_back(slot);
    out.push_back(len);
    out.insert(out.end(), name.begin(), name.begin() + len);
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

namespace {

// The "<nick> changed skin to <skin>" line, History: something a PEER did, the same family as a
// peer-action line. The skin is its registry token, shown as the name it is. Shown only while both the
// host's chat.skin_changes (for the whole session) and this player's own ui.chat.skin_changes are on
// (Ghezra/Multivoid issue 56); the skin itself changes either way.
uint32_t g_devSkinShown = 0;    // [dev] the a1 drill's read: the lines said, and the ones a setting held back
uint32_t g_devSkinHidden = 0;

void PushSkinChangedLine(uint8_t describedSlot, const std::string& skin) {
    const bool session = coop::config::ResolveFlag(::coop::config_registry::rows::chat_skin_changes);
    // skin_line_filter_off, the a1 drill's red arm (skin): never set; both settings are ignored, as before they existed.
    static const bool filterOff = coop::config::ResolveFlag(::coop::config_registry::rows::skin_line_filter_off);
    if (!filterOff && (!session || !coop::config::ResolveFlag(::coop::config_registry::rows::ui_chat_skin_changes))) {
        ++g_devSkinHidden;
        UE_LOGI("handshake: slot %u's skin change to '%s' not shown (%s)", static_cast<unsigned>(describedSlot),
                skin.c_str(), session ? "this player's setting" : "the host's setting");
        return;
    }
    ++g_devSkinShown;
    const std::string nickUtf8 = coop::chat_feed::ToUtf8(NicknameForSlot(describedSlot));
    char line[256];
    if (l10n::Fmt(line, sizeof(line), l10n::T("%1$s changed skin to %2$s"), nickUtf8.c_str(),
                  skin.c_str()) >= 0)
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Presence);
}

// The family's three kinds, in the order of every per-kind column below: [0] skin, [1] plate, [2] colour. The fourth
// refusal log is the roster row's (RefuseRosterRow).
enum Fam { kSkin = 0, kPlate = 1, kColor = 2, kRow = 3 };
constexpr net::ReliableKind kFamKind[3] = {net::ReliableKind::SkinChange, net::ReliableKind::NameplateChange,
                                           net::ReliableKind::NickColorChange};

// Host: the changes of each kind applied for a slot's occupant (PrefApplies), the sender's changes refused
// (PrefRefusals) and the refusals answered with the host's value (PrefAnswers).
coop::roster_ledger::PerSlotState<std::array<uint32_t, 3>> g_prefApplies;
coop::roster_ledger::PerSlotState<std::array<uint32_t, 3>> g_prefRefused;
coop::roster_ledger::PerSlotState<std::array<uint32_t, 3>> g_prefAnswered;
// Host: the pace of the answers, per sender and kind (AnswerSender).
coop::roster_ledger::PerSlotState<std::array<net::IntentBucket, 3>> g_answerBucket;

// Host: re-send a slot's change to every other ready client, the originator excluded.
void ResendToOthers(net::Session& session, uint8_t slot, net::ReliableKind kind,
                    const std::vector<uint8_t>& p) {
    for (int x = 1; x < net::kMaxPeers; ++x) {
        if (x == slot) continue;
        if (!session.IsSlotReady(x)) continue;
        session.SendReliableToSlot(x, kind, p.data(), static_cast<int>(p.size()));
    }
}

// Host: one client's change applied -- stored, its line said where it has one, and re-sent to the others.
void ApplySkinChange(net::Session& session, uint8_t slot, const std::string& name) {
    StoreSkinForSlot(slot, name);
    PushSkinChangedLine(slot, name);
    ResendToOthers(session, slot, net::ReliableKind::SkinChange, BuildSkinChangePayload(slot, name));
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

// The budgets, each above the most an honest player sent in the archived logs. A skin's application puts a persistent
// line on every peer, so it borrows two of Source's chat numbers: tier 1's bucket size, 4, and tier 2's pace, one per
// 10 s (player.cpp:98-101). Source passes a line only while a tier stays above 1 after its spend (two from a full
// bucket) and adds a 0.66 s interval; here the bucket's four pass, and the newest skin is kept where Source drops.
// A plate's or a colour's application is a store and two sends: four at once, then one a second.
constexpr net::IntentBudget kSkinBudget{4.0f, 0.1f};
constexpr net::IntentBudget kPrefBudget{4.0f, 1.0f};

// Host: per slot and kind, the newest changed value and its pace; one struct, so both clear with the occupant.
struct PendingSkin  { std::string value; net::LatestWins pace; };
struct PendingPlate { bool value = false; net::LatestWins pace; };
struct PendingColor { uint32_t value = 0; net::LatestWins pace; };
coop::roster_ledger::PerSlotState<PendingSkin>  g_pendingSkin;
coop::roster_ledger::PerSlotState<PendingPlate> g_pendingPlate;
coop::roster_ledger::PerSlotState<PendingColor> g_pendingColor;

// The family's refusals, one log per kind and one for the roster row, each said at the first after a quiet spell and
// summed per window (coop/net/refusal_tally.h), so a sender at the edge's rate cannot make the log the cost.
net::RefusalTally g_refusals[4] = {net::RefusalTally{"player_handshake skin"}, net::RefusalTally{"player_handshake plate"},
                                   net::RefusalTally{"player_handshake colour"}, net::RefusalTally{"player_handshake roster row"}};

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
// with the host's state): one packet of the same kind for the SENDER's own slot, so a client whose request was refused
// learns what the host holds. The client drops a packet about its own slot as an echo today; making it read this
// answer is the player-choice rows' later step, and until then the packet is the host's side of the contract.
// Paced by the lane's own budget per sender and kind, so a flood of malformed packets cannot make the host answer
// with a flood. Host only, and only to a client; a refusal on a client is a log line.
void AnswerSender(net::Session& session, Fam fam, int sender) {
    if (session.role() != net::Role::Host || sender < 1 || sender >= net::kMaxPeers) return;
    if (!g_answerBucket[sender][fam].Take(kPrefBudget, net::NowMs())) return;
    const uint8_t slot = static_cast<uint8_t>(sender);
    std::vector<uint8_t> p;
    if (fam == kSkin) {
        // Always answered with what the host holds: an empty name is a sender whose Join named no skin yet, and the frame
        // check takes length 0.
        p = BuildSkinChangePayload(slot, coop::roster_ledger::Get(sender).skin);
    } else if (fam == kPlate) {
        p = BuildNameplateChangePayload(slot, coop::nameplate::VisibleForSlot(sender));
    } else {
        p = BuildNickColorChangePayload(slot, coop::nick_color::PackedForSlot(sender));
    }
    if (session.SendReliableToSlot(sender, kFamKind[fam], p.data(), static_cast<int>(p.size())))
        ++g_prefAnswered[sender][fam];
}

void RefuseAndAnswer(net::Session& session, Fam fam, int sender, const char* why) {
    Refuse(fam, sender, why);
    AnswerSender(session, fam, sender);
}

}  // namespace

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
        if (!skin.pace.Owed() && !plate.pace.Owed() && !color.pace.Owed()) continue;
        if (now == 0) now = net::NowMs();
        const uint8_t s = static_cast<uint8_t>(slot);
        if (skin.pace.Due(kSkinBudget, now)) ApplySkinChange(session, s, skin.value);
        if (plate.pace.Due(kPrefBudget, now)) ApplyNameplateChange(session, s, plate.value);
        if (color.pace.Due(kPrefBudget, now)) ApplyNickColorChange(session, s, color.value);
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
}

uint32_t PrefApplies(int slot, net::ReliableKind kind) {
    if (slot < 0 || slot >= net::kMaxPeers) return 0;
    switch (kind) {
    case net::ReliableKind::SkinChange:      return g_prefApplies[slot][0];
    case net::ReliableKind::NameplateChange: return g_prefApplies[slot][1];
    case net::ReliableKind::NickColorChange: return g_prefApplies[slot][2];
    default:                                 return 0;
    }
}

namespace {
int FamOf(net::ReliableKind kind) {
    switch (kind) {
    case net::ReliableKind::SkinChange:      return kSkin;
    case net::ReliableKind::NameplateChange: return kPlate;
    case net::ReliableKind::NickColorChange: return kColor;
    default:                                 return -1;
    }
}
}  // namespace

uint32_t PrefRefusals(int slot, net::ReliableKind kind) {
    const int fam = FamOf(kind);
    return fam < 0 || slot < 0 || slot >= net::kMaxPeers ? 0 : g_prefRefused[slot][fam];
}

uint32_t PrefAnswers(int slot, net::ReliableKind kind) {
    const int fam = FamOf(kind);
    return fam < 0 || slot < 0 || slot >= net::kMaxPeers ? 0 : g_prefAnswered[slot][fam];
}

SkinLineCounts DevSkinLines() { return {g_devSkinShown, g_devSkinHidden}; }

void AnnounceLocalSkin(net::Session& session, const std::string& name) {
    UE_ASSERT_GAME_THREAD("AnnounceLocalSkin");
    if (!coop::skins::IsValidSkinName(name)) return;
    const uint8_t selfSlot = coop::players::Registry::Get().LocalPeerId();
    if (selfSlot >= net::kMaxPeers) return;  // not in a session yet -- the Join will carry it
    const std::vector<uint8_t> p = BuildSkinChangePayload(selfSlot, name);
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
    UE_LOGI("player_handshake: announced local skin '%s' (slot %u)", name.c_str(),
            static_cast<unsigned>(selfSlot));
}

bool HandleSkinChange(net::Session& session,
                      const net::Session::ReliableMessage& msg) {
    UE_ASSERT_GAME_THREAD("ledger row skin (HandleSkinChange)");
    if (const char* why = pw::CheckSkin(msg.payload, msg.payloadLen, CheckMode())) {
        RefuseAndAnswer(session, kSkin, msg.senderPeerSlot, why);
        return true;
    }
    const uint8_t describedSlot = msg.payload[0];
    std::string name;
    if (ParseSkinField(msg.payload + 1, static_cast<size_t>(msg.payloadLen) - 1, &name) == 0 ||
        name.empty()) {
        RefuseAndAnswer(session, kSkin, msg.senderPeerSlot, "name malformed or not a skin name");
        return true;
    }

    if (session.role() == net::Role::Host) {
        // Forgery guard: a client may only change ITS OWN skin.
        if (msg.senderPeerSlot != describedSlot || describedSlot == 0) {
            RefuseAndAnswer(session, kSkin, msg.senderPeerSlot, "a slot not its own");
            return true;
        }
        // The newest value kept, applied at the budget's pace (coop/net/latest_wins.h); an unchanged one costs a compare.
        PendingSkin& pend = g_pendingSkin[describedSlot];
        if (name == coop::roster_ledger::Get(describedSlot).skin) {
            pend.pace.Withdraw();
            return true;
        }
        pend.value = name;
        if (pend.pace.Offer(kSkinBudget, net::NowMs())) ApplySkinChange(session, describedSlot, name);
        return true;
    }

    // Client: only the host relays skin state.
    if (msg.senderPeerSlot != 0) {
        UE_LOGW("player_handshake: SkinChange from non-host senderPeerSlot=%d -- dropping",
                msg.senderPeerSlot);
        return true;
    }
    if (describedSlot == coop::players::Registry::Get().LocalPeerId()) return true;  // our own echo
    StoreSkinForSlot(describedSlot, name);
    PushSkinChangedLine(describedSlot, name);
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

}  // namespace coop::player_handshake
