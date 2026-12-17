// coop/dispatch/event_dispatch_ambient.cpp -- the ambient creatures and fixtures a host runs for everyone: a walking
// tree (AmbientTreeState) and a dirt hole's or beehive branch's place (AmbientFixtureState), the walker's pose and the
// player it hunts (WalkerState, host to all), whether that player has it on screen (WalkerSeen, client to host) and a
// creature's montage start (NpcMontage, host to all).
// These cases moved here from event_dispatch_prop_drive.cpp. Each case validates at the trust boundary and hands off to
// its module. The switch below is the family's membership declaration; nothing re-lists it. Family contract per
// coop/dispatch/event_dispatch.h: true iff msg.kind is in it.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/ambient_creature_sync.h"
#include "coop/creatures/npc_montage_relay.h"
#include "coop/creatures/walker_gaze_host.h"
#include "coop/creatures/walker_state_client.h"
#include "coop/world/ambient_fixture_sync.h"

#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstring>

namespace coop::event_feed {

bool HandleAmbientEvent(net::Session& session,
                        const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::AmbientTreeState: {
        // HOST->ALL.
        if (session.role() == net::Role::Host) {
            UE_LOGW("event_feed: AmbientTreeState from slot %d -- dropping (host-authored)", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::AmbientTreeStatePayload)) {
            UE_LOGW("event_feed: AmbientTreeState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::AmbientTreeStatePayload));
            break;
        }
        net::AmbientTreeStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.landed > 1 || !std::isfinite(p.scale) || p.scale <= 0.f) {
            UE_LOGW("event_feed: AmbientTreeState malformed -- dropping");
            break;
        }
        ::coop::ambient_creature_sync::OnTreeState(p);
        break;
    }
    case net::ReliableKind::AmbientFixtureState: {
        // HOST->ALL.
        if (session.role() == net::Role::Host) {
            UE_LOGW("event_feed: AmbientFixtureState from slot %d -- dropping (host-authored)", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::AmbientFixtureStatePayload)) {
            UE_LOGW("event_feed: AmbientFixtureState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::AmbientFixtureStatePayload));
            break;
        }
        net::AmbientFixtureStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.family > net::ambient_fixture::kShip || p.alive > 1 || p.hasNest > 1 || p.birthKey.len > sizeof(p.birthKey.data) ||
            !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(p.pitch) || !std::isfinite(p.yaw) ||
            !std::isfinite(p.roll)) {
            UE_LOGW("event_feed: AmbientFixtureState malformed -- dropping");
            break;
        }
        ::coop::ambient_fixture_sync::OnState(p);
        break;
    }
    case net::ReliableKind::WalkerSeen: {
        // CLIENT->HOST. The flag, the key, the sender's standing as the walker's target and its distance are the module's to
        // judge, counted there.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: WalkerSeen from slot %d -- dropping (a client's, to the host)", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::WalkerSeenPayload)) {
            UE_LOGW("event_feed: WalkerSeen payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::WalkerSeenPayload));
            break;
        }
        net::WalkerSeenPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        ::coop::walker_gaze_host::OnSeen(p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::WalkerState: {
        // HOST->ALL.
        if (session.role() == net::Role::Host) {
            UE_LOGW("event_feed: WalkerState from slot %d -- dropping (host-authored)", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::WalkerStatePayload)) {
            UE_LOGW("event_feed: WalkerState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::WalkerStatePayload));
            break;
        }
        net::WalkerStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.looking > 1 || p.key.len == 0 || p.key.len > sizeof(p.key.data) ||
            (p.target >= net::kMaxPeers && p.target != 0xFF)) {
            UE_LOGW("event_feed: WalkerState malformed -- dropping");
            break;
        }
        ::coop::walker_state_client::OnState(p);
        break;
    }
    case net::ReliableKind::NpcMontage: {
        // HOST->ALL. The element and the names are the module's to resolve; the rate and position are checked here.
        if (session.role() == net::Role::Host || msg.payloadLen != sizeof(net::NpcMontagePayload)) {
            UE_LOGW("event_feed: NpcMontage of %zu bytes from slot %d -- dropping (host-authored, %zu bytes)",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot, sizeof(net::NpcMontagePayload));
            break;
        }
        net::NpcMontagePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        p.component[sizeof(p.component) - 1] = p.montage[sizeof(p.montage) - 1] = p.section[sizeof(p.section) - 1] = 0;
        if (p.eid == 0 || !std::isfinite(p.rate) || p.rate < 0.f || p.rate > 100.f || !std::isfinite(p.start) ||
            p.start < 0.f || p.start > 3600.f || p.montage[0] == 0) {
            UE_LOGW("event_feed: NpcMontage malformed -- dropping");
            break;
        }
        ::coop::npc_montage_relay::OnReliable(p);
        break;
    }
    default:
        return false;  // not an ambient kind -> event_feed tries the next family
    }
    return true;  // an ambient kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
