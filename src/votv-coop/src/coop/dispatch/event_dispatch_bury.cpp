// coop/dispatch/event_dispatch_bury.cpp -- the buried-item mounds and the holes dug in them: BuryState (host to clients), handed to
// coop::bury_client (mounds) and coop::bury_hole_client (holes), BuryAsk (a client's dig, to the host), handed to
// coop::bury_dig_host, and BuryAnswer (the host's refusal, to a client), handed to coop::bury_dig_client. This is the receive
// boundary of the three kinds: the role, the sender, the length and every field are checked by coop::bury_wire before any lane
// holds the message, and each refusal is counted there. The switch below is the family's membership declaration; nothing
// re-lists it. Family contract per coop/dispatch/event_dispatch.h: returns true iff msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/world/bury/bury_client.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_dig_client.h"
#include "coop/world/bury/bury_dig_host.h"
#include "coop/world/bury/bury_wire.h"

namespace coop::event_feed {

bool HandleBuryEvent(net::Session& session,
                     const net::Session::ReliableMessage& msg) {
    const uint8_t slot = (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers)
                             ? static_cast<uint8_t>(msg.senderPeerSlot) : static_cast<uint8_t>(0xFF);
    const bool hostRole = session.role() == net::Role::Host;
    switch (msg.kind) {
    case net::ReliableKind::BuryState: {
        // HOST->CLIENT: one mound's row, end, pull-out, or the end of a joiner's drain; or the same of a hole. Never relayed.
        coop::bury_wire::Message m;
        if (!coop::bury_wire::Admit(msg.payload, msg.payloadLen, slot, hostRole, m)) break;
        if (coop::bury_wire::IsHoleOp(m.op)) coop::bury_hole_client::OnMessage(m);
        else coop::bury_client::OnMessage(m);
        break;
    }
    case net::ReliableKind::BuryAsk: {
        // CLIENT->HOST: a client's dig. Never relayed. coop::bury_dig_host judges it.
        coop::bury_wire::Ask a;
        if (coop::bury_wire::AdmitAsk(msg.payload, msg.payloadLen, slot, hostRole, a)) coop::bury_dig_host::OnAsk(slot, a);
        break;
    }
    case net::ReliableKind::BuryAnswer: {
        // HOST->CLIENT: the host's refusal of one ask. Never relayed. coop::bury_dig_client says its text.
        coop::bury_wire::Answer a;
        if (coop::bury_wire::AdmitAnswer(msg.payload, msg.payloadLen, slot, hostRole, a)) coop::bury_dig_client::OnAnswer(a);
        break;
    }
    default:
        return false;  // not a bury kind -> event_feed tries the next family
    }
    return true;  // a bury kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
