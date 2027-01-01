// coop/dispatch/event_dispatch_ambient.cpp -- the ambient creatures and fixtures a host runs for everyone: a walking
// tree (AmbientTreeState) and a fixture's place and state (AmbientFixtureState), the walker's pose and the
// player it hunts (WalkerState, host to all), whether a client's player has it on screen (WalkerSeen, client to host), what
// the basalt pillars grew (HexPillarGrow, host to all), a Furfur's showing or vanishing (FurfurState, host to all) and a
// client's ask for the toilet's Furfur (ToiletScareAsk, client to host).
// These cases moved here from event_dispatch_prop_drive.cpp. Each case validates at the trust boundary and hands off to
// its module. The switch below is the family's membership declaration; nothing re-lists it. Family contract per
// coop/dispatch/event_dispatch.h: true iff msg.kind is in it.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/ambient_creature_sync.h"
#include "coop/creatures/furfur_copy.h"
#include "coop/creatures/furfur_toilet.h"
#include "coop/creatures/walker_gaze_host.h"
#include "coop/creatures/walker_state_client.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/world/hexpillar_sync.h"
#include "coop/world/world_speed_sync.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstddef>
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
        const uint8_t topState = p.family == net::ambient_fixture::kBranch  ? 1
                                 : p.family == net::ambient_fixture::kGrave ? net::ambient_fixture::kGraveLastStep
                                                                            : 0;
        if (p.family > net::ambient_fixture::kGrave || p.alive > 1 || p.state > topState ||
            p.birthKey.len > sizeof(p.birthKey.data) ||
            !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(p.pitch) || !std::isfinite(p.yaw) ||
            !std::isfinite(p.roll)) {
            UE_LOGW("event_feed: AmbientFixtureState malformed -- dropping");
            break;
        }
        ::coop::ambient_fixture_sync::OnState(p);
        break;
    }
    case net::ReliableKind::WorldSpeed: {
        // HOST->ALL.
        if (session.role() != net::Role::Client || msg.senderPeerSlot != 0) {
            UE_LOGW("event_feed: WorldSpeed from slot %d -- dropping (host-authored)", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen != sizeof(net::WorldSpeedPayload)) {
            UE_LOGW("event_feed: WorldSpeed payload is %zu bytes, not %zu", static_cast<size_t>(msg.payloadLen),
                    sizeof(net::WorldSpeedPayload));
            break;
        }
        net::WorldSpeedPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (!std::isfinite(p.speed) || p.speed <= 0.f || p.speed > net::kWorldSpeedMax) {
            UE_LOGW("event_feed: WorldSpeed malformed -- dropping");
            break;
        }
        ::coop::world_speed_sync::OnState(p.speed);
        break;
    }
    case net::ReliableKind::WalkerSeen: {
        // CLIENT->HOST. The flag and the key are the module's to judge, counted there.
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
    case net::ReliableKind::HexPillarGrow: {
        // HOST->ALL. As long as its rows are.
        if (session.role() == net::Role::Host) {
            UE_LOGW("event_feed: HexPillarGrow from slot %d -- dropping (host-authored)", msg.senderPeerSlot);
            break;
        }
        constexpr size_t kHead = offsetof(net::HexPillarGrowPayload, rows);
        net::HexPillarGrowPayload p{};
        if (msg.payloadLen <= kHead || msg.payloadLen > sizeof(p)) {
            UE_LOGW("event_feed: HexPillarGrow payload is %zu bytes -- dropping", static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, msg.payloadLen);
        if (p.count == 0 || p.count > net::kHexPillarRows || msg.payloadLen != kHead + p.count * sizeof(p.rows[0])) {
            UE_LOGW("event_feed: HexPillarGrow malformed -- dropping");
            break;
        }
        ::coop::hexpillar_sync::OnGrow(p);
        break;
    }
    case net::ReliableKind::ToiletScareAsk: {
        // CLIENT->HOST. The toilet, the clock and the sender's reach are the module's to judge.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != sizeof(net::ToiletScareAskPayload)) {
            UE_LOGW("event_feed: ToiletScareAsk of %zu bytes from slot %d -- dropping", static_cast<size_t>(msg.payloadLen),
                    msg.senderPeerSlot);
            break;
        }
        net::ToiletScareAskPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        ::coop::furfur_toilet::OnAsk(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::FurfurState: {
        // HOST->every world-ready client; applied on a posted task, as a world actor's spawn is.
        if (session.role() == net::Role::Host || msg.payloadLen != sizeof(net::FurfurStatePayload)) {
            UE_LOGW("event_feed: FurfurState of %zu bytes from slot %d -- dropping", static_cast<size_t>(msg.payloadLen),
                    msg.senderPeerSlot);
            break;
        }
        net::FurfurStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.shown > 1 || p.slot >= net::kMaxPeers || p.seen > 1 || (p.shown == 1 && p.seen != 0) || p.pad != 0 ||
            !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(p.yaw)) {
            UE_LOGW("event_feed: FurfurState malformed -- dropping");
            break;
        }
        ue_wrap::game_thread::Post([p] {
            ::coop::furfur_copy::OnState(p);
        });
        break;
    }
    default:
        return false;  // not an ambient kind -> event_feed tries the next family
    }
    return true;  // an ambient kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
