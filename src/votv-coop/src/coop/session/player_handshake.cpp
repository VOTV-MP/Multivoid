// coop/session/player_handshake.cpp -- the Join handshake: what a peer sends about itself (its
// element id, nickname, skin, display prefs, nick colour, game target, build claim and game build), how
// the receiver writes it into the roster ledger, the host's roster relay, the connect and joined lines,
// and the slot assignment. See coop/session/player_handshake.h.
// The Join's chain: [u32 eid][nick][skin record][flags][colour][game][build claim: sha256 32, u8 flags][game build].
// Its encoder and the version gate's walker are coop/net/join_wire.h; this file applies the first fields.

#include "coop/session/player_handshake.h"

#include "player_handshake_detail.h"  // co-located private header (src tree, not include/)

#include "coop/build_trust/build_trust.h"  // the Join's build claim
#include "coop/game_build/game_build.h"    // the Join's game build
#include "coop/config/config.h"           // persist a host-assigned name
#include "coop/config/config_registry.h"  // the my-name default
#include "coop/dev/hostile_drill_buildsig.h"  // the build_signature arm's signature after the Join
#include "coop/text/utf8_codec.h"
#include "coop/session/session_manager.h"
#include "coop/moderation/mute.h"
#include "coop/moderation/seen_players.h"

#include "coop/element/player.h"
#include "coop/element/registry.h"
#include "coop/net/announce_facts.h"  // SelfHideRed: the lobby-facts drill's red arm
#include "coop/net/join_wire.h"
#include "coop/net/session.h"
#include "coop/net/skin_record.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_shown.h"
#include "coop/player/nameplate.h"
#include "coop/player/hand_item.h"  // hand-item mirrors: reset and slot disconnect
#include "coop/player/nick_color.h"
#include "coop/player/nickname_arbiter.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "coop/version.h"                // kGameTarget, the Join's game field
#include "ue_wrap/core/hot_path_guard.h"
#include "coop/comms/chat_bubbles.h"
#include "coop/comms/chat_feed.h"
#include "coop/notice/hint_feed.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <string>
#include <vector>

namespace coop::player_handshake {

namespace {

// Whether the HOST's Join to a given slot has gone out, per slot. Not a ledger row field: a row setter
// ignores an unoccupied slot, so it would re-send every tick forever before the row is born. PerSlotState
// clears itself when the occupant changes, so a recycled slot's new occupant gets a fresh Join. The
// person's own fields (nick, guid, skin, joinAnnounced) live on the row and die with it. The CLIENT does
// NOT use this -- its latch is g_cliJoinStage below, because row 0's birth (from the host's Join) would
// clear a PerSlotState[0] mid-connection.
coop::roster_ledger::PerSlotState<bool> g_joinSent;

// The client's own send stage, its signature and then its Join: a plain value, cleared only at session
// start (Reset), never at a row transition. A rejoin is a new session, so Reset gives a fresh one; within
// a connection the client sends its Join exactly once, regardless of whether its Join or the host's
// arrives first (the fix for the honest double-Join, field log b134; see MaybeSendJoinToSlot).
enum class ClientJoinStage : uint8_t { None, SignatureSent, JoinSent };
ClientJoinStage g_cliJoinStage = ClientJoinStage::None;

// The connect line already shown for this slot, a one-shot latch outside the row. On the HOST a
// repeat Join is now refused at the top of HandleJoinMessage (g_joinAnswered below), so the host
// never reaches this latch's repeat branch. It stays for the CLIENT: it is the only guard against a
// hostile HOST that sends two Joins (a cheating host), where the second would otherwise reprint the line.
coop::roster_ledger::PerSlotState<bool> g_connectAnnounced;

// Host: whether this occupancy has already sent a Join. A second Join from the same occupant is refused
// and the link kept (MTA CPlayerManager.cpp:79-85); the ledger clears it when the occupant changes, so a
// rejoin is answered again. Latched on ARRIVAL, as MTA (the socket already holds a player): nothing
// retries a Join (the client sends exactly one per connection, g_cliJoinStage), so latching early refuses
// no honest resend.
coop::roster_ledger::PerSlotState<bool> g_joinAnswered;
// The once-per-occupancy refusal line, a second latch so a flood of repeat Joins prints one line.
coop::roster_ledger::PerSlotState<bool> g_joinRefuseLineSaid;

// Host: the Joins from each slot's occupant that passed the version gate and were answered.
coop::roster_ledger::PerSlotState<uint32_t> g_joinsAnswered;

// The skin record's two lines, each said once for a slot's occupant: a content the judge found false, and a backup
// number this build does not know.
coop::roster_ledger::PerSlotState<bool> g_falseSkinSaid;
coop::roster_ledger::PerSlotState<bool> g_unknownBackupSaid;

}  // namespace

// Stores the skin record; the ledger tells coop/player/skin_shown, which decides what is shown and puts it on the
// slot's puppet. External linkage: HandleSkinChange lives in player_handshake_prefs.cpp.
void StoreSkinForSlot(int slot, coop::net::SkinRecord record) {
    if (slot < 0 || slot >= net::kMaxPeers) return;
    if (record.backup != 0 && !coop::skins::ShippedName(record.backup) && !g_unknownBackupSaid[slot]) {
        g_unknownBackupSaid[slot] = true;
        UE_LOGI("player_handshake: slot %d names shipped skin %u, which this build does not know -- shown as '%s'",
                slot, static_cast<unsigned>(record.backup), coop::skins::kNativeSkinName);
    }
    coop::roster_ledger::SetRecord(slot, record);  // itself change-gated
}

void NoteFalseSkin(int slot) {
    if (slot < 0 || slot >= net::kMaxPeers || g_falseSkinSaid[slot]) return;
    g_falseSkinSaid[slot] = true;
    UE_LOGW("handshake: slot %d sent a skin record with a value no pak skin has -- ignored", slot);
}

void TickSkinConverge() {
    // Throttled to one pass per 2 s; the call site stays bare.
    static uint64_t sLastMs = 0;
    const uint64_t now = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    if (now - sLastMs < 2000) return;
    sLastMs = now;
    coop::skin_shown::Converge();
}

namespace {

// The display-prefs flags byte (after the skin record in Join and RosterRow): its bits are
// coop::player_prefs_wire's. Bit 1 rides the Join alone: the host's roster rows never carry it (PrefsFlagsForSlot), and
// only the host reads it (HandleJoinMessage).
using coop::player_prefs_wire::kPrefHideName;
using coop::player_prefs_wire::kPrefNameplateVisible;

uint8_t BuildLocalPrefsFlags() {
    uint8_t f = 0;
    if (coop::nameplate::LocalVisible()) f |= kPrefNameplateVisible;
    if (!coop::config::ResolveFlag(::coop::config_registry::rows::net_show_my_name)) f |= kPrefHideName;
    return f;
}

}  // namespace: the local prefs byte; everything below is shared through player_handshake_detail.h
   //            shared with the sibling TUs via player_handshake_detail.h]

uint8_t PrefsFlagsForSlot(int slot) {
    uint8_t f = 0;
    if (coop::nameplate::VisibleForSlot(slot)) f |= kPrefNameplateVisible;
    return f;
}

void StorePrefsFlagsForSlot(int slot, uint8_t flags) {
    coop::nameplate::StoreVisibleForSlot(slot, (flags & kPrefNameplateVisible) != 0);
}

// The nick colour field, [u8 has][u8 r][u8 g][u8 b] after the prefs byte in Join and RosterRow;
// has=0 leaves the three bytes present but ignored (a fixed 4-byte field).
void AppendNickColorField(std::vector<uint8_t>& out, uint32_t packed) {
    out.push_back(coop::nick_color::IsCustom(packed) ? 1 : 0);
    out.push_back(coop::nick_color::R(packed));
    out.push_back(coop::nick_color::G(packed));
    out.push_back(coop::nick_color::B(packed));
}

// The 4-byte colour field at `p`, stored for `slot`; returns the bytes consumed (0 if absent or
// truncated, the slot's colour untouched).
size_t ParseNickColorField(const uint8_t* p, size_t remaining, int slot) {
    if (remaining < 4) return 0;
    coop::nick_color::StoreForSlot(
        slot, p[0] != 0 ? coop::nick_color::Pack(p[1], p[2], p[3]) : 0u);
    return 4;
}

// The encoding adapters, SanitizeNickname, the local-name stores and the request-and-adopt policy
// live in player_handshake_nick.cpp, declared in player_handshake_detail.h.



const std::string& GuidForSlot(int slot) {
    return coop::roster_ledger::Get(slot).guid;  // GT-asserted inside the ledger
}

void Reset() {
    // The per-slot identity state is the ledger's; clearing a row fires the transition that drives
    // every registered teardown. The load-bearing clear is ClearAll at session stop.
    coop::roster_ledger::Reset();
    coop::hand_item::Reset();  // destroy the hand-item display mirrors and states
    ClearPrefRefusals();
    ResetSignatureState();     // no signature held from the session before
    g_cliJoinStage = ClientJoinStage::None;  // a new session (a rejoin included) re-sends the client's one Join
}

void BuildJoinPayload(uint32_t selfEid, std::vector<uint8_t>& joinPayload) {
    // The fields are this peer's own; the bytes are coop::net::EncodeJoin's (coop/net/join_wire.h), the one encoder
    // the load peer shares. The receiver registers the eid as a mirror in the sender's slot, so packets carrying it
    // resolve through Registry::Get.
    coop::net::JoinFields f;
    f.eid = selfEid;
    // What the human typed, never a suffix the host handed us last time, or a reconnect would ratchet the number up.
    f.nick = coop::text::ToUtf8(RequestedNickname());
    // No guid on the wire: the host keyed a peer's inventory file by a guid the peer named itself, which the receive
    // boundary could only check the shape of. The host derives it from the public key the peer proved at admission
    // (Session::ProvedGuidForSlot); with no reader left the field cannot come back. The skin record is the at-join
    // announce of local_body's pick and backup.
    f.skin = coop::local_body::LocalSkinRecord();
    // The prefs flags (bit 0 = nameplate visible), so a late joiner agrees with a peer that hid its plate before
    // they arrived; then the nick colour.
    f.prefsFlags = BuildLocalPrefsFlags();
    const uint32_t packed = coop::nick_color::LocalPacked();
    f.colorCustom = coop::nick_color::IsCustom(packed);
    f.colorR = coop::nick_color::R(packed);
    f.colorG = coop::nick_color::G(packed);
    f.colorB = coop::nick_color::B(packed);
    // The game target: the other half of the version pair (the build number rides the packet header as the protocol
    // version). The receiver checks it by byte equality at the top of HandleJoinMessage, the wire-level gate that
    // also covers direct connect and env boot, where no browser pre-flight ran.
    f.game = coop::version::kGameTarget;
    // The build claim's hash; a signed build's signature goes ahead of the Join (MaybeSendJoinToSlot). A host judges
    // the claim at the Join seam (player_handshake_version.cpp); a client reads nothing of the host's.
    std::memcpy(f.buildSha, coop::build_trust::Claim().sha256, sizeof(f.buildSha));
    // The game build this peer runs, the key coop/game_build compares. The receiver checks it after the game target:
    // a 0.9.0n player and a 0.10.0 player with one Multivoid share a target and a build number, and only this tells
    // them apart.
    f.gameBuild = coop::game_build::Running().id.key;
    joinPayload = coop::net::EncodeJoin(f);
}

void MaybeSendJoinToSlot(net::Session& session, int slot,
                         std::vector<uint8_t>& joinPayload,
                         bool& joinPayloadBuilt) {
    // From the net-pump connect edge each tick. The boot-thread writer SetLocalNickname runs once
    // before the pump sends any Join.
    UE_ASSERT_GAME_THREAD("g_localNick/g_joinSent (MaybeSendJoinToSlot)");
    if (slot < 0 || slot >= net::kMaxPeers) return;
    // The client's Join-sent latch is a plain connect-edge stage, cleared only at session start (Reset),
    // NOT the per-slot ledger state: on a client row 0 is born from the HOST's own Join, which clears a
    // PerSlotState[0] mid-connection, so a client whose Join went out first would re-send a second one
    // (the honest double-Join, field log b134). The HOST keeps the per-slot PerSlotState, so a recycled
    // slot's new occupant gets a fresh Join. A mismatched client still sends its Join either way, so the
    // host's symmetric version gate still closes the wire.
    const bool isClient = (session.role() == net::Role::Client);
    if (isClient ? g_cliJoinStage == ClientJoinStage::JoinSent : g_joinSent[slot]) return;
    // The first Join waits for our own Player element: sent with senderElementId 0 the receiver
    // installs no mirror, and Registry::Get(senderElementId) would never resolve for the session. A
    // client allocates one pump tick after AssignPeerSlot; the host has its element at pump start.
    const coop::element::ElementId selfEidProbe =
        coop::players::Registry::Get().LocalPlayerElementId();
    if (selfEidProbe == coop::element::kInvalidId) {
        return;  // retry next tick
    }
    if (!joinPayloadBuilt) {
        BuildJoinPayload(selfEidProbe, joinPayload);
        UE_LOGI("handshake: Join to slot %d asks for '%s' (%zu bytes)",
                slot, ue_wrap::log::Name(RequestedNickname()).c_str(), static_cast<size_t>(joinPayload[4]));
        joinPayloadBuilt = true;
    }
    // The client's signature goes first, on the Join's lane, so the host holds it when the Join arrives. The host
    // sends none. A refused send is retried next tick at its own stage.
    if (isClient && g_cliJoinStage == ClientJoinStage::None) {
        if (!SendBuildSignature(session, slot)) return;
        g_cliJoinStage = ClientJoinStage::SignatureSent;
    }
    if (session.SendReliableToSlot(slot, net::ReliableKind::Join,
                                   joinPayload.data(),
                                   static_cast<int>(joinPayload.size()))) {
        if (isClient) {
            g_cliJoinStage = ClientJoinStage::JoinSent;
            coop::dev::hostile_drill::buildsig::SendAfterJoin(session, slot);  // [dev] a no-op unless its arm sent
        } else {
            g_joinSent[slot] = true;
        }
    }
    // A failed send is retried next tick.
}

namespace {

// The person-state teardown, driven by the ledger's row transition rather than a disconnect
// callback: it fires on a replacement too (a recycled slot goes from one peer to the next with
// no absence between, and the next would inherit the skin, colour, plate and bubble), and it
// receives snapshots, so it no longer depends on running before the nickname is cleared.
void OnSlotReplaced_TearDownPerson(int slot, const coop::roster_ledger::Row& outgoing,
                                   const coop::roster_ledger::Row& /*incoming*/) {
    if (!outgoing.occupied()) return;  // nothing was there; nothing to tear down
    coop::nameplate::OnSlotDisconnected(slot);   // plate pref back to visible
    coop::nick_color::OnSlotDisconnected(slot);  // nick colour back to default
    coop::chat_bubbles::OnSlotDisconnected(slot);  // no inherited bubble
    coop::hand_item::OnSlotDisconnected(static_cast<uint8_t>(slot));  // drop the hand mirror
}

}  // namespace

void InstallLedgerSubscribers() {
    // Idempotent inside the ledger (deduped by function pointer), so a Stop and Start in one
    // process cannot double-fire every teardown.
    coop::roster_ledger::SubscribeSlotReplaced(&OnSlotReplaced_TearDownPerson);
    InstallRosterPulseSubscriber();  // player_handshake_roster.cpp
    coop::skin_shown::Install();     // a replaced puppet may still stand: the new row has no record to put on it
}


uint32_t JoinsAnswered(int slot) {
    return (slot >= 0 && slot < net::kMaxPeers) ? g_joinsAnswered[slot] : 0;
}

bool IsValidGuid(const std::string& guid) {
    if (guid.size() != 32) return false;
    for (char c : guid) {
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex) return false;
    }
    return true;
}

bool HandleJoinMessage(net::Session& session,
                       const net::Session::ReliableMessage& msg) {
    // Writes the sender's ledger row. Dispatched from event_feed::Update on the game thread, which
    // reconciles the ledger before draining reliables, so on the host the sender's row exists by
    // the time its Join lands (the Join arrives over a configured lane, the reconcile's birth
    // condition).
    UE_ASSERT_GAME_THREAD("ledger row (HandleJoinMessage)");
    const int senderSlot = msg.senderPeerSlot;
    if (senderSlot < 0 || senderSlot >= net::kMaxPeers) {
        UE_LOGW("player_handshake: Join has invalid senderPeerSlot=%d -- dropping",
                senderSlot);
        return true;
    }
    // A joined peer that sends a second Join is a protocol error. The host refuses it and KEEPS the
    // link, as MTA: CPlayerManager::Create returns no player on a known socket (CPlayerManager.cpp:79-85)
    // and CGame::Packet_PlayerJoinData returns on that (CGame.cpp:1811-1814). Latched on arrival, as
    // MTA's (the socket already holds a player), before the length and version work, so a repeat --
    // well-formed, undersized or mismatched -- costs only this compare, refused once per occupancy (MTA
    // logs each attempt). Nothing retries a Join: the client sends exactly one per connection, so
    // latching early refuses no honest resend. A client reads nothing of this -- a host that double-Joins
    // is out of scope here (a cheating host), guarded by g_connectAnnounced.
    if (session.role() == net::Role::Host) {
        if (g_joinAnswered[senderSlot]) {
            if (!g_joinRefuseLineSaid[senderSlot]) {
                g_joinRefuseLineSaid[senderSlot] = true;
                UE_LOGI("player_handshake: slot %d sent a second Join in one occupancy; it and any later "
                        "one are refused unanswered, the link kept", senderSlot);
            }
            return true;
        }
        g_joinAnswered[senderSlot] = true;  // latch on arrival (MTA); a later Join from this occupant is refused
        CloseSignatureOf(session, senderSlot);  // and a signature after the Join comes too late
    }
    // An undersized Join is dropped rather than degraded to no-mirror routing, which would leave
    // the peer without the stale-generation defence for the session; the sender's retry produces a
    // well-formed one. The header's protocol version keeps an older layout from misaligning here.
    if (msg.payloadLen < 4) {
        UE_LOGW("player_handshake: Join payload %zu B too short for the 4-byte prefix "
                "(senderSlot=%d) -- dropping",
                static_cast<size_t>(msg.payloadLen), senderSlot);
        return true;
    }
    // The wire version gate first, before any identity side effect (player_handshake_version.cpp):
    // byte equality on the peer's game target (the build number is the header's protocol version,
    // equal by construction), and on a host the verdict on the peer's build claim; a mismatch or a
    // malformed chain refuses and closes (a host Kick with a feed line, a client Fail popup). A
    // refused joiner is the already-handled "connected, never Joined, disconnected" lifecycle.
    // This handler's own walk below stops after the colour and reads neither the game nor the claim.
    if (ValidateJoinVersionOrRefuse(session, senderSlot, msg.payload, msg.payloadLen))
        return true;
    if (session.role() == net::Role::Host)
        ++g_joinsAnswered[senderSlot];  // the hostile-drill instrument (counts Joins answered past the gate)
    // On a client this Join is the host introducing itself, and row 0 is born here: the host's
    // player number is a role constant, so no wire field and no dependence on the roster pulse. On
    // the host the sender's row was born by the reconcile.
    if (session.role() == net::Role::Client && senderSlot == 0) {
        // The host's own packets are never relayed, so its occupancy carries no context.
        coop::roster_ledger::InstallRow(0, coop::roster_ledger::kHostPlayerNo,
                                        /*bornGeneration=*/0, /*originContext=*/0);
    }
    // This walk is one of three readers of the Join chain that must agree field for field with
    // coop::net::EncodeJoin and ExtractJoinVersionFields (coop/net/join_wire.h): change a field in all three.
    uint32_t senderElementId = 0;
    std::memcpy(&senderElementId, msg.payload, 4);
    const uint8_t* nickStart = msg.payload + 4;
    size_t nickRemaining = msg.payloadLen - 4;
    std::wstring nick = coop::roster_ledger::Get(senderSlot).nick;
    size_t nickFieldLen = 0;  // bytes the nick field [u8 len][bytes] occupies (0 if malformed/absent)
    if (nickRemaining > 0) {
        const int len = nickStart[0];
        if (1 + len <= static_cast<int>(nickRemaining)) {
            nickFieldLen = 1 + static_cast<size_t>(len);
            if (len > 0) nick = FromUtf8(nickStart + 1, len);
        }
    }
    // The inventory identity is hex(SHA-256(pubkey)[0..16]) of the key the peer proved at
    // admission, published by the net thread and read here on the game thread. The 32-hex-chars
    // validation it used to need (the value is a host filesystem path component under
    // coop_players/) is structural now, and no peer can name a row that is not its own. Only the
    // host can answer; a client's store is empty.
    if (session.role() == coop::net::Role::Host) {
        const std::string proved = session.ProvedGuidForSlot(senderSlot);
        if (IsValidGuid(proved)) {
            coop::roster_ledger::SetGuid(senderSlot, proved);
            // A mute kept from before is on the row before the roster goes out.
            coop::moderation::mute::ConformSlot(senderSlot);
        } else {
            // Unreachable on the admission path (a seat is spent only after a verified proof); if
            // it fires, the exchange changed shape and this peer's stored inventory would read as a
            // new player's.
            UE_LOGW("handshake: slot %d has no PROVED identity guid -- its stored "
                    "inventory cannot be found (admission changed shape?)", senderSlot);
        }
    }
    // The skin record follows the nick. A false content counts as nothing said and the walk goes on behind it; a false
    // layout ends the walk, so the prefs and the colour behind it are not read.
    size_t skinFieldLen = 0;
    if (nickFieldLen > 0 && nickFieldLen < nickRemaining) {
        coop::net::SkinRecord skin;
        const auto verdict = coop::player_prefs_wire::JudgeSkinRecord(
            nickStart + nickFieldLen, nickRemaining - nickFieldLen, &skin, &skinFieldLen);
        if (verdict == coop::player_prefs_wire::SkinVerdict::FalseContent)
            NoteFalseSkin(senderSlot);
        else if (skin != coop::net::SkinRecord{})
            StoreSkinForSlot(senderSlot, coop::player_prefs_wire::AsTaken(std::move(skin), senderSlot));
    }
    // The prefs flags follow the record; absent, the defaults (visible) stand.
    if (skinFieldLen > 0 && nickFieldLen + skinFieldLen < nickRemaining) {
        const uint8_t prefsFlags = nickStart[nickFieldLen + skinFieldLen];
        if (session.role() == net::Role::Host) {
            // A client's ask: what is drawn is the host's to decide, before the roster goes out.
            coop::nameplate::StoreAskedForSlot(senderSlot, (prefsFlags & kPrefNameplateVisible) != 0);
            ConformPlate(session, senderSlot);
            // The player's own say over the server list showing their name, for the host's announce (announce_facts).
            coop::roster_ledger::SetShowName(senderSlot, coop::net::announce_facts::SelfHideRed() || (prefsFlags & kPrefHideName) == 0);
        } else {
            StorePrefsFlagsForSlot(senderSlot, prefsFlags);
        }
        // The nick colour follows the flags byte.
        const size_t colorOff = nickFieldLen + skinFieldLen + 1;
        if (colorOff < nickRemaining)
            ParseNickColorField(nickStart + colorOff, nickRemaining - colorOff,
                                senderSlot);
    }
    WithdrawOwedPrefs(senderSlot);  // the Join's values are the newest; an older owed change is not applied after them
    // A mirror Player element for this sender, so packets carrying its senderElementId resolve
    // here; 0 means no element yet, and routing falls back to the sender slot. Range-validated
    // against the sender's role first: a host must send a host-range eid and a client a peer-range
    // one, and a mismatch (a forged Join, a relay loop) drops the mirror install rather than
    // corrupt the per-slot mapping; the nickname still displays.
    if (senderElementId != 0u &&
        senderElementId != coop::element::kInvalidId) {
        const bool senderIsHost = (senderSlot == 0);
        if (!coop::element::Registry::IsAllowedSenderEid(
                senderIsHost, senderElementId)) {
            UE_LOGW("player_handshake: Join senderElementId=0x%08x out of "
                    "allowed %s range (senderSlot=%d) -- dropping mirror "
                    "install; nickname will still display",
                    senderElementId,
                    senderIsHost ? "host" : "peer",
                    senderSlot);
        } else {
            coop::players::Registry::Get().EstablishMirrorForSlot(
                static_cast<uint8_t>(senderSlot), senderElementId);
        }
    }
    // The nickname sanitiser at the trust boundary: the string came from a peer and lands in the
    // nameplate and the chat feed, where a newline or a right-to-left override would inject into
    // the widget text; the length cap bounds the widget overflow.
    nick = SanitizeNickname(nick);
    // The host is the canonical namer: two clients typing the same name cannot see each other's
    // choice, so uniqueness is decided by the one peer that sees every name, and the assignment
    // reaches everyone on the RosterRow, whose nick sits in the fixed prefix above the
    // applyDeclared gate for that reason. Unconditional: Assign is the identity when nothing
    // collides, so a name takes one path to a row.
    if (session.role() == net::Role::Host)
        nick = coop::nickname_arbiter::Assign(senderSlot, nick);
    coop::roster_ledger::SetNick(senderSlot, nick);
    // The nameplate of this sender's puppet.
    if (RemotePlayer* p = coop::players::Registry::Get().Puppet(
            static_cast<uint8_t>(senderSlot))) {
        p->SetNickname(nick);
    }
    // Two phases, phrased by role: the Join means the peer is connecting (it has not loaded the
    // world or spawned), so "connecting" here and "joined the game" later, when its puppet spawns
    // (AnnouncePeerSpawned); on the client the Join comes from the host, so "Connecting to <host>'s
    // game". Both transient: the joined line is the event history keeps. Once per join, latched
    // (g_connectAnnounced clears with the slot's occupant, so a peer that leaves and rejoins is
    // announced again). On the host this branch is unreachable -- a repeat Join is refused at the top --
    // so it fires only on a client whose HOST double-Joins (a cheating host).
    if (g_connectAnnounced[senderSlot]) {
        UE_LOGI("player_handshake: slot %d connect line already shown -- suppressing the "
                "repeat (a double-Join host, client-side)", senderSlot);
    } else {
        g_connectAnnounced[senderSlot] = true;
        const std::string nickUtf8 = coop::chat_feed::ToUtf8(nick);
        char line[256];
        const int written =
            session.role() == net::Role::Client
                ? l10n::Fmt(line, sizeof(line), l10n::T("Connecting to %1$s's game..."), nickUtf8.c_str())
                : l10n::Fmt(line, sizeof(line), l10n::T("%1$s is connecting to the game..."), nickUtf8.c_str());
        if (written >= 0) {
            coop::hint_feed::Style st;
            st.keep = coop::hint_feed::Keep::Transient;
            coop::hint_feed::Say(std::string(line),
                                 session.role() == net::Role::Client ? coop::hint_feed::Kind::Notice
                                                                     : coop::hint_feed::Kind::Connecting,
                                 st);
        }
        UE_LOGI("player_handshake: slot %d connect line shown ('%s')", senderSlot,
                ue_wrap::log::Name(nick).c_str());
    }
    // On the host this Join came from a client: the two-way roster broadcast (MTA's initial data
    // stream) tells every client about the joiner and the joiner about every client. The eid guard is
    // defensive -- a client now waits for its own element before sending its Join (MaybeSendJoinToSlot),
    // so an eid of 0 or kInvalidId no longer reaches here, and a broadcast of one would bind no mirror.
    if (session.role() == net::Role::Host &&
        senderElementId != 0u &&
        senderElementId != coop::element::kInvalidId) {
        BroadcastRosterFromHost(session, senderSlot, senderElementId, nick);
    }
    // The seen-players registry records the peer's durable identity (guid, nick, IP, last seen) on
    // the host, after the guid and nick stores so it reads the landed values.
    if (session.role() == net::Role::Host)
        coop::seen_players::TouchOnJoin(session, senderSlot);
    return true;
}

namespace {

// The one door for "<nick> joined the game", latched once per join (cleared on slot disconnect),
// so the puppet-spawn and world-ready seams can both call it in either order without a repeat and
// a mid-session respawn stays silent. Said at once: the line's point is to coincide with the body
// appearing, give or take the hint feed's one-second window that gathers a burst of joins into one row.
void AnnounceJoinerOnce(int slot) {
    UE_ASSERT_GAME_THREAD("ledger row joinAnnounced (AnnounceJoinerOnce)");
    if (slot < 1 || slot >= net::kMaxPeers) return;  // slot 0 = host self; never "joins"
    if (coop::roster_ledger::Get(slot).joinAnnounced) return;
    coop::roster_ledger::SetJoinAnnounced(slot, true);
    const std::string nickUtf8 = coop::chat_feed::ToUtf8(NicknameForSlot(static_cast<uint8_t>(slot)));
    char line[256];
    if (l10n::Fmt(line, sizeof(line), l10n::T("%1$s joined the game"), nickUtf8.c_str()) >= 0) {
        coop::hint_feed::Style st;
        st.actor = nickUtf8;
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Join, st);
    }
    UE_LOGI("player_handshake: slot %d joined the game (announced at puppet appearance)", slot);
}

}  // namespace

void AnnouncePeerSpawned(net::Role role, int slot) {
    // From net_pump the moment a remote peer's puppet spawns, the visible appearance (a world-ready
    // plus 5 s announce ran about 6 s before the puppet in a measured join). On the host net_pump
    // gates the call on IsSlotWorldReady, so a pre-world menu pose cannot spawn the puppet early;
    // in that order OnClientWorldReady announces instead.
    if (role == net::Role::Client && slot == 0) {
        // The self-join line, delayed 5 s: our own join cover still covers the world at the
        // spawn moment. Transient.
        const std::string hostUtf8 = coop::chat_feed::ToUtf8(NicknameForSlot(0));
        char line[256];
        if (l10n::Fmt(line, sizeof(line), l10n::T("Joined %1$s's game"), hostUtf8.c_str()) >= 0) {
            coop::hint_feed::Style st;
            st.delayMs = 5000;
            st.keep = coop::hint_feed::Keep::Transient;
            coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Notice, st);
        }
        return;
    }
    AnnounceJoinerOnce(slot);
}

void OnClientWorldReady(int slot) {
    // The host's reverse-order cover: a puppet that spawned before its world-ready (a pre-world
    // loading pose) skipped the spawn-seam announce, so world-ready announces it; in the normal
    // order this is a no-op.
    if (slot < 1 || slot >= net::kMaxPeers) return;
    if (coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot)) != nullptr)
        AnnounceJoinerOnce(slot);
}

bool HandleAssignPeerSlot(net::Session& session,
                          const net::Session::ReliableMessage& msg) {
    // The host's slot assignment. Without it a client would self-stamp slot 1, and a second client
    // with the same local id would drop the first's ItemActivate as its own loopback.
    if (msg.payloadLen < sizeof(net::AssignPeerSlotPayload)) {
        UE_LOGW("player_handshake: AssignPeerSlot payload too short (%zu < %zu)",
                static_cast<size_t>(msg.payloadLen), sizeof(net::AssignPeerSlotPayload));
        return true;
    }
    net::AssignPeerSlotPayload p{};
    std::memcpy(&p, msg.payload, sizeof(p));
    // Only the host sends this: the host's receive edge refuses a client's copy (client_authorship.h).
    // A valid client slot; slot 0 is the host's own.
    if (p.slot < 1 || p.slot >= net::kMaxPeers) {
        UE_LOGW("player_handshake: AssignPeerSlot slot=%u out of range [1..%u) -- dropping",
                p.slot, static_cast<unsigned>(net::kMaxPeers));
        return true;
    }
    coop::players::Registry::Get().SetLocalPeerId(p.slot);
    UE_LOGI("player_handshake: host assigned us peer slot %u (Registry::LocalPeerId now %u)",
            p.slot, coop::players::Registry::Get().LocalPeerId());
    // Roster rows that arrived before this stamp were parked, since a row about our own slot was
    // indistinguishable from one about a remote peer; applied in arrival order now.
    OnLocalPeerIdStamped(session);
    // The host's Player element id, if included, installs a mirror in slot 0 so the host's packets
    // resolve here; 0 or invalid means the host had no element yet, and the receivers route by
    // slot.
    if (p.hostElementId != 0u &&
        p.hostElementId != coop::element::kInvalidId) {
        // Through the one validator every receiver uses.
        if (!coop::element::Registry::IsAllowedHostAllocatedEid(p.hostElementId)) {
            UE_LOGW("player_handshake: AssignPeerSlot hostElementId=0x%08x is "
                    "not in host range -- dropping mirror install",
                    p.hostElementId);
        } else {
            coop::players::Registry::Get().EstablishMirrorForSlot(
                coop::players::kPeerIdHost, p.hostElementId);
        }
    } else {
        UE_LOGI("player_handshake: AssignPeerSlot host had no Element id yet "
                "(boot/seed race) -- routing will use senderPeerSlot");
    }
    return true;
}

// The live display-pref changes (SkinChange, NameplateChange, NickColorChange) live in
// player_handshake_prefs.cpp; the shared internals in player_handshake_detail.h.

}  // namespace coop::player_handshake
