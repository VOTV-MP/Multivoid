// coop/world/bury/bury_use_host.h -- the host runs a hole's own verb for a client. A client's use of a hole (BuryAsk Use) names the host's
// hole id and carries the held item's record as BuryCarry chunks under the ask's request id (coop/world/bury/bury_use_wire); a fill (BuryAsk
// Fill) names a hole and a ball by its prop eid. The receive boundary (coop/world/bury/bury_wire) has admitted the bytes; this module
// joins an ask to its tail by (slot, request id), judges, and runs the game's own body. A fill is judged at its ask: the hole already gone
// is counted and unanswered (the host's own physics filled it first); a ball eid naming no living prop is Refused(dead), a prop that does not
// fill a hole Refused(dead), a ball more than 300 cm from the hole or from the puppet Refused(far); on a pass the hole's own box overlap
// runs with the host's copy of the ball. A use with a held dirtball (UseCarried: the hole id and the ball's prop eid, no tail) is judged in
// a use's order, with the ball a living prop_dirtball_C and remote_prop::IsDrivenBy(ball, sender) the hand test (Refused(hand), said once
// with what the drive table shows); it runs with the ball as the puppet's holding_actor, restored on every path, and the ball gone answers
// Consumed, its end reaching the client as the prop lane's. Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/world/bury/bury_wire.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_use_host {

// Stores the session pointer (the judge and its answers read it).
void Install(coop::net::Session* session);

// One admitted BuryAsk Use or Fill from client slot `slot` (HOST). A use is judged when its tail completes, in this order (an ask past the
// sender's ask budget never reaches it: counted, said once, dropped unanswered; a tail naming no ask, a tail that does not parse, and an ask
// whose tail does not complete within the assembly's TTL are dropped and counted, unanswered). One use of a sender waits at a time: a
// second ask of the same sender while one waits is Refused(busy) and never runs. When the tail completes:
//   the hole id names a living hole, else Refused(dead);
//   the hole within 300 cm in total of the sender's puppet, else Refused(far);
//   the hand lane's owed state applied first (hand_item::ApplyOwedNow), then hand_carry::JudgeTail: the record's class equals what the
//     hand lane shows and its name the hand's name (else Refused(hand)), and the lane's rule passes it: an erie plush is Refused(erie) and a
//     list_farmPlants row Refused(plant) (trackers ERIE-RISE-NO-LANE and PLANT-IN-HOLE), a class or row not readable yet Refused(hand).
// A joined use waits until requester_feedback::Ready() (Refused(cannot) when those seams are refused for the process), then hand_carry::HandScope builds the span copy in the puppet's hand and the hole's
// own playerUsedOn runs with the puppet as the player, inside requester_feedback::Scope(slot, request id). The copy destroyed answers
// Consumed; a copy the verb left (filterItems) is
// closed unpublished and answers Refused(filter). The buried copy, the grab mound and the hole's end are the lanes that already cross
// them. A Consumed the link refuses is sent again for 30 s, then given up (counted, said once).
void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask);

// One admitted BuryCarry chunk from client slot `slot` (HOST): assembled only for a use of that sender that asked, within the chunks a record
// needs, and while the sender has a world; else dropped before assembly, counted and said once. The use it completes is joined to its ask,
// then judged and run by Tick, at most two uses a tick over every sender.
void OnCarryChunk(uint8_t slot, const coop::net::BlobChunkPayload& chunk);

// Every net-pump tick (HOST): half-assembled tails and asks past their TTL are dropped, and a Consumed answer the link refused is sent
// again.
void Tick();

// A peer left: what it had asked, half sent or had held for the feedback seams goes with it (counted), and a Consumed owed to it is said and
// dropped.
void OnPeerGone(uint8_t slot);

// The session's end: says what this session judged, and forgets it.
void OnDisconnect();

}  // namespace coop::bury_use_host
