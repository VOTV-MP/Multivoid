// coop/dev/end_drill.h -- [dev] the drill of the ends the engine tells the creature, trash, owner-entity and hook lanes
// and a prop's element (the end_drill row). Each lane's actor is ended, mostly on a route ProcessEvent does not see, and
// the peer's copy must go.
//
// Arm run (host and one guest): a creature ended by its lifespan and by K2_DestroyActor, a rain clump ended while it
// falls, twenty rain clumps that land as piles, an eye of the host's and one of the guest's, a guest's hook, and the
// guest ending its own copy of the host's eye; a prop ended by its lifespan, eighty in one tick, eighty more in a tick
// whose scan of dead elements is due, a prop by the destroy call, and a landed clump's pile ended before its land is
// sent. A leg with a control first mutes its lane's handler for what it ends (coop/dev/end_red) and must see the fault. The judging side reads the lane's own tables at a marker sent behind the
// lane's own messages; the host says 'rig: VERDICT end-drill PASS|FAIL|INVALID'. Arm alone (the host, no guest): a
// creature, a rain clump, an eye, a hook, a prop and eighty props are ended, and no lane's table may still hold one; a
// thousand more say what their drain costs. Its red end_red=props mutes prop_end's handler alone: the clump leg passes
// and the prop leg fails on the element still held; a scan that may have taken it first makes the leg again, bounded.
//
// Every wait ends on an event; a bound passing says INVALID and names the step. Dev only; game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::end_drill {

// Hear the watched actors' ends, after the lanes have subscribed theirs, and open the marker's door. A latched read
// when the row is off.
void Install(coop::net::Session* session);

void Tick(coop::net::Session* session);
void OnDisconnect();

// An EntityDestroy or a PropDestroy arrived off the wire, told by the entity dispatcher. A latched read when off.
void NoteWireEntityDestroy(uint32_t eid);
void NoteWirePropDestroy(uint32_t eid);
// A PropConvert arrived, told the same way; `kind` is its propconvert_kind.
void NoteWirePropConvert(uint32_t eid, uint8_t kind);

}  // namespace coop::dev::end_drill
