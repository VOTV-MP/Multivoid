// coop/dispatch/event_dispatch_food.cpp -- a world food's reliable kinds: its condition (FoodState, host to all), a
// client's bite (FoodBite) and the food it let go (FoodRelease), both client to host, and the food in a hand (FoodHand,
// holder to all). These cases moved here from event_dispatch_prop_drive.cpp. Each case validates at the trust boundary
// and hands off to coop::props::prop_food_sync. The switch below is the family's membership declaration; nothing
// re-lists it. Family contract per coop/dispatch/event_dispatch.h: true iff msg.kind is in it.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/props/prop_food_sync.h"     // a world food's condition and a client's bite

#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstring>

namespace coop::event_feed {

bool HandleFoodEvent(net::Session& session,
                     const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::FoodState: {
        // HOST->ALL: refused from a client at the host's edge (client_authorship).
        if (msg.payloadLen < sizeof(net::FoodStatePayload)) {
            UE_LOGW("event_feed: FoodState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::FoodStatePayload));
            break;
        }
        net::FoodStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len == 0 || p.key.len > sizeof(p.key.data) || !std::isfinite(p.temperature) ||
            !std::isfinite(p.ripeness) || !std::isfinite(p.poisonDelay) || !std::isfinite(p.poisonStrength)) {
            UE_LOGW("event_feed: FoodState malformed -- dropping");
            break;
        }
        ::coop::props::prop_food_sync::OnState(p);
        break;
    }
    case net::ReliableKind::FoodBite: {
        // CLIENT->HOST: never relayed. The host's lane judges it.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: FoodBite from slot %d on this role -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::FoodBitePayload)) {
            UE_LOGW("event_feed: FoodBite payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::FoodBitePayload));
            break;
        }
        net::FoodBitePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len == 0 || p.key.len > sizeof(p.key.data)) {
            UE_LOGW("event_feed: FoodBite malformed -- dropping");
            break;
        }
        ::coop::props::prop_food_sync::OnBite(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::FoodRelease: {
        // CLIENT->HOST: never relayed. The host's lane judges it.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: FoodRelease from slot %d on this role -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::FoodStatePayload)) {
            UE_LOGW("event_feed: FoodRelease payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::FoodStatePayload));
            break;
        }
        net::FoodStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len == 0 || p.key.len > sizeof(p.key.data) || !std::isfinite(p.temperature) ||
            !std::isfinite(p.ripeness)) {
            UE_LOGW("event_feed: FoodRelease malformed -- dropping");
            break;
        }
        ::coop::props::prop_food_sync::OnRelease(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::FoodHand: {
        // ANY->ALL: a client's copy is relayed at the host's receive edge (session_lanes.h).
        if (msg.senderPeerSlot < 0 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: FoodHand from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::FoodHandPayload)) {
            UE_LOGW("event_feed: FoodHand payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::FoodHandPayload));
            break;
        }
        net::FoodHandPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (!std::isfinite(p.temperature) || !std::isfinite(p.ripeness)) {
            UE_LOGW("event_feed: FoodHand malformed -- dropping");
            break;
        }
        if (p.uses < 0) {  // every receiver judges it; the host has relayed it already
            ::coop::props::prop_food_sync::OnBadHand(msg.senderPeerSlot);
            break;
        }
        ::coop::props::prop_food_sync::OnHand(msg.senderPeerSlot, p);
        break;
    }
    default:
        return false;  // not a food kind -> event_feed tries the next family
    }
    return true;  // a food kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
