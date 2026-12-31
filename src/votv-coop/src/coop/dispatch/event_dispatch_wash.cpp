// coop/dispatch/event_dispatch_wash.cpp -- a wash of what is no grime decal: AtvWash, an ATV's dirt (coop::atv_wash), and
// SurfaceWash, how clean a sink, a toilet or a shower is (coop::surface_wash). The case validates at the trust boundary.
// The switch below is the family's membership declaration; nothing re-lists it. Family contract per
// coop/dispatch/event_dispatch.h: returns true iff msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/interactables/atv_wash.h"
#include "coop/interactables/surface_wash.h"

#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::event_feed {

bool HandleWashEvent(net::Session& session, const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::AtvWash: {
        // CLIENT->HOST: a client washed an ATV it does not sync. HOST->CLIENT: a wash for the ATV this client syncs, or the
        // dirt back to a client whose wash was refused. Never relayed as sent: coop::atv_wash judges a client's and hands it
        // on itself.
        const bool fromClient = msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers;
        if ((session.role() == net::Role::Host ? !fromClient : msg.senderPeerSlot != 0) ||
            msg.payloadLen != sizeof(net::AtvWashPayload)) {
            UE_LOGW("event_feed: AtvWash dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::AtvWashPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.what > net::kAtvWashDirt || (session.role() == net::Role::Host && p.what != net::kAtvWashFall)) {
            UE_LOGW("event_feed: AtvWash dropped (slot %d sent what=%u)", msg.senderPeerSlot, static_cast<unsigned>(p.what));
            break;
        }
        coop::atv_wash::OnWash(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::SurfaceWash: {
        // CLIENT->HOST: a client changed how clean a sink, a toilet or a shower is. HOST->CLIENT: the host's value. Never relayed:
        // coop::surface_wash judges a client's and tells every client itself.
        const bool fromClient = msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers;
        if ((session.role() == net::Role::Host ? !fromClient : msg.senderPeerSlot != 0) ||
            msg.payloadLen != sizeof(net::SurfaceWashPayload)) {
            UE_LOGW("event_feed: SurfaceWash dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::SurfaceWashPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::surface_wash::OnMessage(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    default:
        return false;  // not a wash kind -> event_feed tries the next family
    }
    return true;  // a wash kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
