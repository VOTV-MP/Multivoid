// coop/dispatch/event_dispatch_bury.cpp -- the host's mounds: BuryState (host to clients), handed to coop::bury_client. This is
// the receive boundary of the kind: the role, the sender, the length and every field are checked by coop::bury_wire before
// any lane holds the message, and each refusal is counted there. The switch below is the family's membership declaration;
// nothing re-lists it. Family contract per coop/dispatch/event_dispatch.h: returns true iff msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/world/bury/bury_client.h"
#include "coop/world/bury/bury_wire.h"

namespace coop::event_feed {

bool HandleBuryEvent(net::Session& session,
                     const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::BuryState: {
        // HOST->CLIENT: one mound's row, end, pull-out, or the end of a joiner's drain. Never relayed. coop::bury_client.
        const uint8_t slot = (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers)
                                 ? static_cast<uint8_t>(msg.senderPeerSlot) : static_cast<uint8_t>(0xFF);
        coop::bury_wire::Message m;
        if (coop::bury_wire::Admit(msg.payload, msg.payloadLen, slot, session.role() == net::Role::Host, m))
            coop::bury_client::OnMessage(m);
        break;
    }
    default:
        return false;  // not a bury kind -> event_feed tries the next family
    }
    return true;  // a bury kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
