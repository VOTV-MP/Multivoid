// coop/dispatch/event_dispatch_far_double.cpp -- a friend's double: FarDouble (host to one client, the order) and FarDoubleReport
// (client to host, what came of it), both handed to coop::far_double. Each case validates at the trust boundary. The switch below is
// the family's membership declaration; nothing re-lists it. Family contract per coop/dispatch/event_dispatch.h: returns true iff
// msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/player/far_double.h"

#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::event_feed {

bool HandleFarDoubleEvent(net::Session& session, const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::FarDouble: {
        net::FarDoublePayload p{};
        if (session.role() != net::Role::Client || msg.senderPeerSlot != 0 || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: FarDouble dropped (role, sender slot %d or size %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::far_double::OnOrder(p);   // it checks the slot
        break;
    }
    case net::ReliableKind::FarDoubleReport: {
        net::FarDoubleReportPayload p{};
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: FarDoubleReport dropped (role, sender slot %d or size %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::far_double::OnReport(p, msg.senderPeerSlot);
        break;
    }
    default:
        return false;
    }
    return true;
}

}  // namespace coop::event_feed
