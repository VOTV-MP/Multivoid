// coop/dispatch/event_dispatch_world.cpp -- the ambient and world-event reliable-kind case
// bodies (the firefly, the event cue, fire and snapshot, the alarm, the server box, the
// roaches, the inventory pickup, chat, the host's world save, the sky, the red sky, lightning, weather,
// the host's building pieces for a joiner) and the shared sender-eid range check; see coop/dispatch/event_dispatch.h.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/element/registry.h"

#include "coop/building/building_snapshot.h"  // the host's building pieces, to a joiner
#include "coop/building/building_state.h"     // the host's walls, posters and rugs, born, changed and ended
#include "coop/comms/chat_sync.h"
#include "coop/comms/mute_notice.h"
#include "coop/commands/command_sync.h"
#include "coop/world/alarm_sync.h"
#include "coop/interactables/serverbox_sync.h"  // the host-authoritative signal-server state
#include "coop/interactables/server_upgrade_sync.h"  // the servers' physical upgrades
#include "coop/creatures/roach_sync.h"           // the host-authoritative roach snapshot
#include "coop/save/save_notice.h"               // the host's world was saved
#include "coop/world/event_active_sync.h"
#include "coop/world/event_cue_sync.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/explosion_sync.h"
#include "coop/world/fuse_tower_ops.h"
#include "coop/world/fuse_tower_rows.h"
#include "coop/world/firefly_sync.h"
#include "coop/world/vent_crawler_sync.h"
#include "coop/world/power_grid.h"
#include "coop/items/inventory_pickup_sync.h"
#include "coop/world/sky_sync.h"
#include "coop/world/weather_lightning.h"
#include "coop/world/weather_redsky.h"
#include "coop/world/creature_event_relay.h"
#include "coop/world/weather_badsun.h"
#include "coop/world/weather_sync.h"
#include "coop/world/sleep_events.h"         // the host's waiting dreamer, and a client's claim of its dream

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstring>

namespace coop::event_feed {

// The role-range validation for an inbound eid-carrying packet. Without it a malicious client
// could stamp a packet with the host's sender element id, the Registry would resolve it to the
// host's Player Element, and the receiver would apply the packet's effect under host identity.
// The range partition makes that impersonation detectable at the wire boundary: host-role
// packets must carry host-range eids and client-role packets peer-range eids. True when the
// eid is in range or no compare is possible (the 0 sentinel, an invalid sender slot); logs and
// returns false on out-of-range. The per-peer stale-generation defence lives in the session's
// sender-epoch latch, applied to every inbound packet by the transport; this helper keeps the
// role-range half because the eid range is the sender's claimed role, a wire-format trust
// boundary independent of that.
bool VerifySenderEidRange(int senderPeerSlot,
                          uint32_t senderElementId,
                          const char* kind) {
    if (senderElementId == 0u ||
        senderElementId == coop::element::kInvalidId) {
        return true;  // 0 sentinel; no compare. peer-slot fallback applies.
    }
    if (senderPeerSlot < 0) return true;  // unknown sender; skip range check
    const bool senderIsHost = (senderPeerSlot == 0);
    if (!coop::element::Registry::IsAllowedSenderEid(
            senderIsHost, senderElementId)) {
        UE_LOGW("event_feed: %s senderElementId=0x%08x out of allowed %s "
                "range (senderPeerSlot=%d) -- dropping (role impersonation?)",
                kind, senderElementId,
                senderIsHost ? "host" : "peer",
                senderPeerSlot);
        return false;
    }
    return true;
}

bool HandleWorldEvent(const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::FireflySpawn: {
        // The peer-symmetric ambient firefly: any peer may originate one (each runs its own spawner
        // near its own camera and shares), and the host relays a client's spawn to the other
        // clients. No trust gate, a cosmetic transient particle; the origin never receives its own
        // send, so the receiver always materialises another peer's firefly at its world position.
        if (msg.payloadLen < sizeof(net::FireflySpawnPayload)) {
            UE_LOGW("event_feed: FireflySpawn payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::FireflySpawnPayload));
            break;
        }
        net::FireflySpawnPayload fp{};
        std::memcpy(&fp, msg.payload, sizeof(fp));
        coop::firefly_sync::OnReliable(fp);
        break;
    }
    case net::ReliableKind::EventCue: {
        // The host-authoritative cosmetic emitter cue. Only the host originates one (it is the sole
        // event producer; clients run a dormant scheduler), so this only ever runs on a client and
        // always replays the host's cue emitter. No trust gate needed for a cosmetic transient; the
        // sender epoch and the host-only send topology already bound it.
        if (msg.payloadLen < sizeof(net::EventCuePayload)) {
            UE_LOGW("event_feed: EventCue payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::EventCuePayload));
            break;
        }
        net::EventCuePayload ep{};
        std::memcpy(&ep, msg.payload, sizeof(ep));
        coop::event_cue_sync::OnReliable(ep);
        break;
    }
    case net::ReliableKind::VentCrawlState: {
        // The host's vent crawl as a joiner finds it, host to client. The host's receive edge refuses a client's
        // copy (client_authorship.h); OnState drops it on a host.
        if (msg.payloadLen < sizeof(net::VentCrawlStatePayload)) {
            UE_LOGW("event_feed: VentCrawlState payload too short (%zu < %zu)", static_cast<size_t>(msg.payloadLen),
                    sizeof(net::VentCrawlStatePayload));
            break;
        }
        net::VentCrawlStatePayload vp{};
        std::memcpy(&vp, msg.payload, sizeof(vp));
        coop::vent_crawler_sync::OnState(vp);
        break;
    }
    case net::ReliableKind::EventFire: {
        // The host-authoritative scheduled or story event fired: the client replays the native verb
        // per the replay policy (the level, save and cosmetic flips no lane carries; lane-covered
        // rows are logged and skipped there). World-mutating and host-authored, like the weather:
        // a client's copy is refused at the host's receive edge (client_authorship.h).
        if (msg.payloadLen < sizeof(net::EventFirePayload)) {
            UE_LOGW("event_feed: EventFire payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::EventFirePayload));
            break;
        }
        net::EventFirePayload fp{};
        std::memcpy(&fp, msg.payload, sizeof(fp));
        coop::event_fire_sync::OnReliable(fp);
        break;
    }
    case net::ReliableKind::EventSnapshot: {
        // The host-to-joiner in-flight event registry entry at the world-ready edge. The same trust
        // shape as the event fire: world-mutating, host-only origin, never relayed.
        if (msg.payloadLen < sizeof(net::EventSnapshotPayload)) {
            UE_LOGW("event_feed: EventSnapshot payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::EventSnapshotPayload));
            break;
        }
        net::EventSnapshotPayload sp{};
        std::memcpy(&sp, msg.payload, sizeof(sp));
        coop::event_active_sync::OnReliable(sp);
        break;
    }
    case net::ReliableKind::AlarmState: {
        // The base radar alarm shared-world toggle, both directions by design: host to all is the
        // canonical state, client to host a local transition request (the client's own scan or stop
        // press); the role validation lives in the module, where a client drops non-host senders.
        // Not relayed by the transport: the host's reaction to a client's request is its own
        // poll-driven broadcast, never a forward of the client packet.
        if (msg.payloadLen < sizeof(net::AlarmStatePayload)) {
            UE_LOGW("event_feed: AlarmState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::AlarmStatePayload));
            break;
        }
        net::AlarmStatePayload ap{};
        std::memcpy(&ap, msg.payload, sizeof(ap));
        coop::alarm_sync::OnReliable(ap, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::ServerState: {
        // The host-authoritative signal-server state, host to clients only; the client drives the
        // real actor (a raw write of the broken flag and the reflected check). A client's copy is
        // refused at the host's receive edge (client_authorship.h).
        if (msg.payloadLen != sizeof(net::ServerStatePayload)) {
            UE_LOGW("event_feed: ServerState payload of the wrong size (%zu, not %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::ServerStatePayload));
            break;
        }
        net::ServerStatePayload sp{};
        std::memcpy(&sp, msg.payload, sizeof(sp));
        coop::serverbox_sync::OnReliable(sp);
        break;
    }
    case net::ReliableKind::ServerRepair: {
        // A client's finished repair of a server box, client to host only; the module runs it or answers the
        // presser with the state row, and drops it on a client.
        if (msg.payloadLen != sizeof(net::ServerRepairPayload)) {
            UE_LOGW("event_feed: ServerRepair payload of the wrong size (%zu, not %zu)", static_cast<size_t>(msg.payloadLen),
                    sizeof(net::ServerRepairPayload));
            break;
        }
        net::ServerRepairPayload rp{};
        std::memcpy(&rp, msg.payload, sizeof(rp));
        coop::serverbox_sync::OnRepair(rp, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::ServerUpgradeState: {
        // A box's upgrade op (client to host) or a refusal (host to the op's author), and a page of every box's level
        // (host to all), told apart by the op byte. Role and trust gates live in server_upgrade_sync.
        const uint8_t upslot =
            (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers)
                ? static_cast<uint8_t>(msg.senderPeerSlot)
                : static_cast<uint8_t>(0xFF);
        const bool page = msg.payloadLen >= 1 && msg.payload[0] == net::kServerUpgradeCanonical;
        const size_t want = page ? sizeof(net::ServerUpgradeCanonicalPayload) : sizeof(net::ServerUpgradeOpPayload);
        if (msg.payloadLen != want) {
            UE_LOGW("event_feed: ServerUpgradeState payload of the wrong size (%zu, not %zu)",
                    static_cast<size_t>(msg.payloadLen), want);
            break;
        }
        if (page) {
            net::ServerUpgradeCanonicalPayload cp{};
            std::memcpy(&cp, msg.payload, sizeof(cp));
            coop::server_upgrade_sync::OnCanonical(cp, upslot);
        } else {
            net::ServerUpgradeOpPayload op{};
            std::memcpy(&op, msg.payload, sizeof(op));
            coop::server_upgrade_sync::OnOp(op, upslot);
        }
        break;
    }
    case net::ReliableKind::PowerGridState: {
        // The base's generators: the host's rows (host to all) or a client's op on one, a repair, a service, an
        // upgrade or a hit (client to host). Role, reach and trust gates live in power_grid::OnReliable.
        if (msg.payloadLen < sizeof(net::PowerGridPayload)) {
            UE_LOGW("event_feed: PowerGridState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PowerGridPayload));
            break;
        }
        net::PowerGridPayload gp{};
        std::memcpy(&gp, msg.payload, sizeof(gp));
        const uint8_t gslot =
            (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers)
                ? static_cast<uint8_t>(msg.senderPeerSlot)
                : static_cast<uint8_t>(0xFF);
        coop::power_grid::OnReliable(gp, gslot);
        break;
    }
    case net::ReliableKind::FuseTowerState: {
        // The fuse towers, coordinate and radio: the host's rows (host to all) or a client's op on one, a press or
        // a fuse it moved (client to host). Role, reach and trust gates live in the two modules; the rows are
        // admitted here (a row no tower sends is dropped), and an op's kind, op and index are judged at the host.
        if (msg.payloadLen < sizeof(net::FuseTowerPayload)) {
            coop::fuse_tower_ops::OnShortPayload(static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::FuseTowerPayload tp{};
        std::memcpy(&tp, msg.payload, sizeof(tp));
        if (msg.senderPeerSlot < 0 || msg.senderPeerSlot >= net::kMaxPeers) break;
        const auto tslot = static_cast<uint8_t>(msg.senderPeerSlot);
        if (tp.op == net::kFuseTowerOpRows) {
            if (tslot == 0) {  // the host's alone
                coop::fuse_tower_rows::AdmitRows(tp);
                coop::fuse_tower_rows::OnRows(tp);
            }
        } else {
            coop::fuse_tower_ops::OnOp(tp, tslot);
        }
        break;
    }
    case net::ReliableKind::RoachState: {
        // The host-authoritative roach-infestation snapshot, paged. The client assembles the pages
        // and applies by ordinal (driving location, rotation and scale, or rebuilding through the game's
        // own add and delete). A client's copy is refused at the host's receive edge (client_authorship.h).
        if (msg.payloadLen < sizeof(net::RoachStatePayload)) {
            UE_LOGW("event_feed: RoachState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::RoachStatePayload));
            break;
        }
        net::RoachStatePayload rp{};
        std::memcpy(&rp, msg.payload, sizeof(rp));
        coop::roach_sync::OnState(rp);
        break;
    }
    case net::ReliableKind::InventoryPickup: {
        // A peer collected an item into its inventory: play the native inventory cue at the
        // broadcast position. Peer-symmetric, host-relayed, cosmetic; the origin never receives its
        // own send.
        if (msg.payloadLen < sizeof(net::InventoryPickupPayload)) {
            UE_LOGW("event_feed: InventoryPickup payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::InventoryPickupPayload));
            break;
        }
        net::InventoryPickupPayload ip{};
        std::memcpy(&ip, msg.payload, sizeof(ip));
        coop::inventory_pickup_sync::OnReliable(ip);
        break;
    }
    case net::ReliableKind::ChatMessage: {
        // A client's chat intent, client to host only. Identity comes from the transport slot, so a
        // peer cannot speak as someone else. No length check or log line here: OnReliable takes the
        // sender's chat rate first and then judges the length, so a flood of short messages is
        // limited like any other; the text is decoded strictly there before it can enter the
        // lobby's record or reach a screen.
        if (msg.senderPeerSlot < 0 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: ChatMessage invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        coop::chat_sync::OnReliable(msg.payload, msg.payloadLen, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::ChatSpeaker: {
        // Who the chat line that follows is from, host to client; it always immediately precedes
        // its line on the same ordered lane.
        if (msg.payloadLen < sizeof(net::ChatSpeakerPayload)) {
            UE_LOGW("event_feed: ChatSpeaker payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::ChatSpeakerPayload));
            break;
        }
        net::ChatSpeakerPayload sp{};
        std::memcpy(&sp, msg.payload, sizeof(sp));
        coop::chat_sync::OnChatSpeaker(sp);
        break;
    }
    case net::ReliableKind::ChatLine: {
        // The host's authored chat row, carrying the line sequence that is the order.
        if (msg.payloadLen < sizeof(net::ChatLinePayload)) {
            UE_LOGW("event_feed: ChatLine payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::ChatLinePayload));
            break;
        }
        // Only the host authors: the host's receive edge refuses a client's copy (client_authorship.h).
        net::ChatLinePayload lp{};
        std::memcpy(&lp, msg.payload, sizeof(lp));
        coop::chat_sync::OnChatLine(lp);
        break;
    }
    case net::ReliableKind::ChatChannels:
        // The host's channel table, host to client. The receipt judges the size and every field before it takes it.
        coop::chat_sync::OnTable(msg.payload, msg.payloadLen);
        break;
    case net::ReliableKind::ChatAnswer:
        // The host's answer to this client's own line, host to client; judged whole by the receipt.
        coop::chat_sync::OnChatAnswer(msg.payload, msg.payloadLen);
        break;
    case net::ReliableKind::WorldSaved: {
        // The host saved its world or tried to, host to client. Only the host authors: the host's receive edge refuses a
        // client's copy (client_authorship.h).
        if (msg.payloadLen < sizeof(net::WorldSavedPayload)) {
            UE_LOGW("event_feed: WorldSaved payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::WorldSavedPayload));
            break;
        }
        net::WorldSavedPayload sp{};
        std::memcpy(&sp, msg.payload, sizeof(sp));
        if (sp.outcome < static_cast<uint8_t>(net::WorldSaveOutcome::Saved) ||
            sp.outcome > static_cast<uint8_t>(net::WorldSaveOutcome::Unknown)) {
            UE_LOGW("event_feed: WorldSaved outcome=%u unknown -- dropping", static_cast<unsigned>(sp.outcome));
            break;
        }
        coop::save_notice::OnWorldSaved(sp);
        break;
    }
    case net::ReliableKind::CommandRequest: {
        // A client's command line, client to host only. Identity comes from the transport slot. No
        // length check or log line here: OnRequest takes the sender's rate first and then judges the
        // length, so a flood of malformed requests is limited like any other.
        if (msg.senderPeerSlot < 0 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: CommandRequest invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        coop::command_sync::OnRequest(msg.payload, msg.payloadLen, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::CommandReply: {
        // The host's answer to this client's command: one private feed line.
        if (msg.payloadLen < sizeof(net::CommandReplyPayload)) {
            UE_LOGW("event_feed: CommandReply payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::CommandReplyPayload));
            break;
        }
        // Only the host answers: the host's receive edge refuses a client's copy (client_authorship.h).
        net::CommandReplyPayload rp{};
        std::memcpy(&rp, msg.payload, sizeof(rp));
        coop::command_sync::OnReply(rp);
        break;
    }
    case net::ReliableKind::MuteNotice:
        // The host's word to this player about their own mute: one feed line, checked whole where it is read.
        coop::mute_notice::OnNotice(msg.payload, msg.payloadLen);
        break;
    case net::ReliableKind::SkyState: {
        // The host-authoritative night-sky orientation, moon phase and eye, host to client, refused from a client
        // at the host's receive edge like the clock. The client writes the sky mesh's world rotation and the moon
        // phase and runs the sky's setEye for the eye.
        if (msg.payloadLen < sizeof(net::SkyStatePayload)) {
            UE_LOGW("event_feed: SkyState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::SkyStatePayload));
            break;
        }
        net::SkyStatePayload sp{};
        std::memcpy(&sp, msg.payload, sizeof(sp));
        // The NaN and infinity guard before the raw float writes (a NaN rotation is a rotator
        // assert or a garbage transform). The rotations are bounded angles and the moon phase a
        // material scalar; the module re-checks too.
        if (!std::isfinite(sp.skyPitch) || !std::isfinite(sp.skyYaw) ||
            !std::isfinite(sp.skyRoll) || !std::isfinite(sp.moonPhase)) {
            UE_LOGW("event_feed: SkyState non-finite floats -- dropping");
            break;
        }
        coop::sky_sync::OnReliable(sp);
        break;
    }
    case net::ReliableKind::RedSky: {
        // The red sky's edge: the host sends its red sky as each run of the gamemode's toggle
        // leaves it (watched at the script gate); the receiver runs the same toggle on its own
        // gamemode when its sky differs.
        if (msg.payloadLen < sizeof(net::RedSkyPayload)) {
            UE_LOGW("event_feed: RedSky payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::RedSkyPayload));
            break;
        }
        net::RedSkyPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // Host trust-bound: the red sky is host-only; a client's copy is refused at the host's receive edge
        // (client_authorship.h). The role-range trust on the sender element id.
        if (!VerifySenderEidRange(msg.senderPeerSlot, p.senderElementId,
                                   "RedSky")) {
            break;
        }
        if (p.state != 0 && p.state != 1) {
            UE_LOGW("event_feed: RedSky state=%u out of range -- dropping",
                    static_cast<unsigned>(p.state));
            break;
        }
        net::RedSkyPayload pCopy = p;
        ue_wrap::game_thread::Post([pCopy] {
            ::coop::weather_redsky::Apply(pCopy);
        });
        break;
    }
    case net::ReliableKind::BadSun: {
        // Whether a Bad Sun exists: the host sends it as each call that changes it leaves it (watched at the
        // script gate); the receiver spawns one through the gamemode's verb or destroys its inactive copies.
        if (msg.payloadLen < sizeof(net::BadSunPayload)) {
            UE_LOGW("event_feed: BadSun payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::BadSunPayload));
            break;
        }
        net::BadSunPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // Host trust-bound: a client's copy is refused at the host's receive edge (client_authorship.h). The
        // role-range trust on the sender element id.
        if (!VerifySenderEidRange(msg.senderPeerSlot, p.senderElementId, "BadSun")) {
            break;
        }
        if (p.state != 0 && p.state != 1) {
            UE_LOGW("event_feed: BadSun state=%u out of range -- dropping",
                    static_cast<unsigned>(p.state));
            break;
        }
        net::BadSunPayload pCopy = p;
        ue_wrap::game_thread::Post([pCopy] {
            ::coop::weather_badsun::Apply(pCopy);
        });
        break;
    }
    case net::ReliableKind::CreatureEventActive: {
        // A creature's whole count of running events: the host sends it as each `setEvent` of that creature leaves
        // it (watched at the script gate), at its enrolment and at a joiner's world-ready; the receiver applies it
        // to its mirror's registration in the gamemode's event count.
        if (msg.payloadLen < sizeof(net::CreatureEventActivePayload)) {
            UE_LOGW("event_feed: CreatureEventActive payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::CreatureEventActivePayload));
            break;
        }
        net::CreatureEventActivePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // Host trust-bound: a client's copy is refused at the host's receive edge (client_authorship.h). The id is
        // the creature's, host-allocated, not a sender's: checked against the host range, not the sender's.
        if (!coop::element::Registry::IsAllowedHostAllocatedEid(p.elementId)) {
            UE_LOGW("event_feed: CreatureEventActive eid=%u is not a host-allocated id -- dropping", p.elementId);
            break;
        }
        if (p.count > 8) {
            UE_LOGW("event_feed: CreatureEventActive eid=%u count=%u out of range -- dropping", p.elementId,
                    static_cast<unsigned>(p.count));
            break;
        }
        net::CreatureEventActivePayload pCopy = p;
        ue_wrap::game_thread::Post([pCopy] {
            ::coop::creature_event_relay::OnReliable(pCopy);
        });
        break;
    }
    case net::ReliableKind::LightningStrike: {
        // A lightning strike of the host's world, sent as its begin play left it on the ground: the client
        // bears its own copy there, a show only (coop/world/weather_lightning).
        if (msg.payloadLen < sizeof(net::LightningStrikePayload)) {
            UE_LOGW("event_feed: LightningStrike payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::LightningStrikePayload));
            break;
        }
        net::LightningStrikePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // Host trust-bound: the strike is host-only; a client's copy is refused at the host's receive edge
        // (client_authorship.h). The role-range trust on the sender element id.
        if (!VerifySenderEidRange(msg.senderPeerSlot, p.senderElementId,
                                   "LightningStrike")) {
            break;
        }
        // The trust boundary: the location must be finite and within sane bounds.
        if (!std::isfinite(p.locX) || !std::isfinite(p.locY) || !std::isfinite(p.locZ) ||
            std::fabs(p.locX) > coop::net::kMaxCoord ||
            std::fabs(p.locY) > coop::net::kMaxCoord ||
            std::fabs(p.locZ) > coop::net::kMaxCoord) {
            UE_LOGW("event_feed: LightningStrike loc out of bounds (%.0f, %.0f, %.0f) -- dropping",
                    p.locX, p.locY, p.locZ);
            break;
        }
        net::LightningStrikePayload pCopy = p;
        ue_wrap::game_thread::Post([pCopy] {
            ::coop::weather_lightning::Apply(pCopy);
        });
        break;
    }
    case net::ReliableKind::ExplosionSpawn:
        // A host explosion for this client to re-spawn. The host is the only author (client_authorship.h
        // refuses a client's copy at the host's receive edge); the receive validates the bytes itself.
        ::coop::explosion_sync::OnSpawnReceived(msg.payload, msg.payloadLen);
        break;
    case net::ReliableKind::WeatherState: {
        // The host-authoritative weather state. The receiver looks up its local day-night cycle and
        // invokes the cycle's mutator UFunctions to apply each delta; see the weather sync's apply.
        if (msg.payloadLen < sizeof(net::WeatherStatePayload)) {
            UE_LOGW("event_feed: WeatherState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::WeatherStatePayload));
            break;
        }
        net::WeatherStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // Host trust-bound: the weather is host-only; a client's copy is refused at the host's receive edge
        // (client_authorship.h). The role-range trust on the sender element id.
        if (!VerifySenderEidRange(msg.senderPeerSlot, p.senderElementId,
                                   "WeatherState")) {
            break;
        }
        // The trust boundary: every float the receiver writes into engine memory must be finite and
        // within a sane range. The rain scalars are unitless and small (the chances reach about a
        // hundred), the fog density about 15 at most, the wind about 50; a generous bound of a
        // thousand catches garbage and NaN without clamping any legitimate value. The wind floats
        // are written raw into the wind actor and the fog and rain floats validated here too, one
        // trust boundary in one check.
        const float vals[] = {
            p.rainStrength, p.rainLightningChance, p.rainDeactivateChance, p.rainWindSpeed,
            p.rain, p.finalFogDensity, p.fogAlpha, p.fogStrength,
            p.windSpeedBg, p.windStrengthBg, p.windSpeedRain, p.windStrengthRain
        };
        bool bad = false;
        for (float v : vals) {
            if (!std::isfinite(v) || std::fabs(v) > 1.0e3f) { bad = true; break; }
        }
        if (bad) {
            UE_LOGW("event_feed: WeatherState floats out of bounds (rain=%.2f lc=%.2f dc=%.2f "
                    "ws=%.2f fog=%.2f windBg=%.2f/%.2f windRain=%.2f/%.2f) -- dropping",
                    p.rainStrength, p.rainLightningChance, p.rainDeactivateChance,
                    p.rainWindSpeed, p.finalFogDensity, p.windSpeedBg, p.windStrengthBg,
                    p.windSpeedRain, p.windStrengthRain);
            break;
        }
        net::WeatherStatePayload pCopy = p;
        ue_wrap::game_thread::Post([pCopy] {
            ::coop::weather_sync::ApplyFromHost(pCopy);
        });
        break;
    }
    case net::ReliableKind::BuildingSnapshot: {
        // The host's walls, nails, posters and rugs, to a joining client at its connect replay. Exact length and op here;
        // the sender, the ranges and the class are judged on the game thread (coop/building/building_snapshot).
        net::BuildingSnapshotPayload p{};
        if (msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: BuildingSnapshot payload is %zu bytes, not %zu -- dropping",
                    static_cast<size_t>(msg.payloadLen), sizeof(p));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.op > net::kBuildingSnapshotEnd) {
            UE_LOGW("event_feed: BuildingSnapshot op %u is not one -- dropping", static_cast<unsigned>(p.op));
            break;
        }
        const int slot = msg.senderPeerSlot;
        ue_wrap::game_thread::Post([p, slot] { ::coop::building_snapshot::OnMsg(p, slot); });
        break;
    }
    case net::ReliableKind::BuildingState: {
        // One op of the host's wall and poster births, changes and ends, a chunked blob. The chunk is assembled, the sender
        // and every field judged on the game thread (coop/building/building_state).
        if (msg.payloadLen < sizeof(net::BlobChunkPayload)) {
            UE_LOGW("event_feed: BuildingState payload too short (%zu < %zu)", static_cast<size_t>(msg.payloadLen),
                    sizeof(net::BlobChunkPayload));
            break;
        }
        net::BlobChunkPayload chunk{};
        std::memcpy(&chunk, msg.payload, sizeof(chunk));
        const int slot = msg.senderPeerSlot;
        ue_wrap::game_thread::Post([chunk, slot] { ::coop::building_state::OnChunk(chunk, slot); });
        break;
    }
    case net::ReliableKind::DreamerState:
    case net::ReliableKind::DreamerClaim: {
        // The host's dreamer to a client, or a client's claim to the host (coop/world/sleep_events). The size, the sender's
        // role and slot, and every field, before any use.
        const bool state = msg.kind == net::ReliableKind::DreamerState;
        const char* const name = state ? "DreamerState" : "DreamerClaim";
        const int slot = msg.senderPeerSlot;
        if (msg.payloadLen != sizeof(net::DreamerPayload) || (state ? slot != 0 : (slot < 1 || slot >= net::kMaxPeers))) {
            UE_LOGW("event_feed: %s of %zu bytes from slot %d refused", name, static_cast<size_t>(msg.payloadLen), slot);
            break;
        }
        net::DreamerPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        bool ok = p.waiting <= 1 && p.reserved[0] == 0 && p.reserved[1] == 0 && p.reserved[2] == 0 && p.day >= 0 &&
                  p.day <= 100000 && p.dream.len < sizeof(p.dream.data) && (p.waiting == 1) == (p.dream.len > 0) &&
                  (state || p.waiting == 1);
        for (uint8_t i = 0; ok && i < sizeof(p.dream.data); ++i) {
            const char c = p.dream.data[i];
            ok = i < p.dream.len ? ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
                                 : c == 0;
        }
        if (!ok) {
            UE_LOGW("event_feed: %s from slot %d refused: a field out of range", name, slot);
            break;
        }
        if (state) ue_wrap::game_thread::Post([p] { ::coop::sleep_events::OnDreamerState(p); });
        else ue_wrap::game_thread::Post([p, slot] { ::coop::sleep_events::OnDreamerClaim(p, static_cast<uint8_t>(slot)); });
        break;
    }
    default:
        return false;  // not a world-family kind -> event_feed tries the next family
    }
    return true;  // a world-family kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
