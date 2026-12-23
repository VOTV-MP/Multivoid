// coop/dispatch/event_dispatch_wisp.cpp -- what a wisp does to a player: the killer wisp's WispGrab and WispTear, a
// coloured wisp's WispTouch, all host to client, and the touched player's WispTouchAnswer, client to host.
// The switch below is the family's membership declaration; nothing re-lists it. Family contract per
// coop/dispatch/event_dispatch.h: returns true iff msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/wisp_tear_mirror.h"
#include "coop/creatures/wisp_touch.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::event_feed {

bool HandleWispEvent(net::Session& session, const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::WispGrab: {
        // The host's killer wisp grabbed this peer's puppet; the host neutralised its own death
        // and tells the owner to ragdoll-die after a fixed delay. Host-only origin;
        // wisp_tear_mirror verifies the addressed element id. Not relayed.
        if (msg.payloadLen < sizeof(net::WispGrabPayload)) {
            UE_LOGW("event_feed: WispGrab payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::WispGrabPayload));
            break;
        }
        net::WispGrabPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        ue_wrap::game_thread::Post([p] { coop::wisp_tear_mirror::OnWispGrab(p); });
        break;
    }
    case net::ReliableKind::WispTear: {
        // The fatality tear on the local wisp mirror, then the deferred hold of the victim's
        // puppet. Host-only origin; the wisp is resolved by element id; not relayed.
        if (msg.payloadLen < sizeof(net::WispTearPayload)) {
            UE_LOGW("event_feed: WispTear payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::WispTearPayload));
            break;
        }
        net::WispTearPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        ue_wrap::game_thread::Post([p] { coop::wisp_tear_mirror::OnWispTear(p); });
        break;
    }
    case net::ReliableKind::WispTouch: {
        // A wisp's touch of this player. Exact length; wisp_touch judges the rest on the game thread.
        if (msg.payloadLen != sizeof(net::WispTouchPayload)) {
            UE_LOGW("event_feed: WispTouch payload is %zu bytes -- dropping", static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::WispTouchPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        ue_wrap::game_thread::Post([p] { coop::wisp_touch::OnTouch(p.wispEid); });
        break;
    }
    case net::ReliableKind::WispTouchAnswer: {
        // CLIENT->HOST: whether the touched player's scene is on. Never relayed. Handled in the drain, not posted, so
        // that a departure this tick finds an answer that was drained before it.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != sizeof(net::WispTouchAnswerPayload)) {
            UE_LOGW("event_feed: WispTouchAnswer dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::WispTouchAnswerPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.begun > 1) {
            UE_LOGW("event_feed: WispTouchAnswer from slot %d dropped (begun %u)", msg.senderPeerSlot, p.begun);
            break;
        }
        coop::wisp_touch::OnAnswer(msg.senderPeerSlot, p.wispEid, p.begun != 0);
        break;
    }
    default:
        return false;  // not a wisp kind -> event_feed tries the next family
    }
    return true;  // a wisp kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
