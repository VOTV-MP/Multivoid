// coop/creatures/kerfur_hold_sync.h -- the object an Omega carries hangs on every copy of that Omega.
//
// The held prop is an ordinary prop of the host's: its birth and its end cross on the prop lanes, but they do not say
// that it hangs on an Omega, so a client's copy lay where it was born. The host watches the three bodies that write
// `holdObject` (holdObject_kerf, dropObject, and Dest, the held prop's own end) and sends KerfurHoldState: the Omega, the
// prop, and where the prop sits on `grabPivot`. A joiner gets one per carrying Omega. A client hangs its copy of the prop
// on its copy of the Omega, raises the arms and, since a copy's tick is off, keeps the pivot in its hands; it never writes `holdObject`, which is the host's alone. A word whose
// Omega or prop has no copy yet waits, the newest of each Omega, for the bind of either.
//
// The host's word goes out once the held prop has its element id, which its birth gets at the next pump tick. Who puts a
// thing into an Omega's hands or takes it back is coop/creatures/kerfur_object_carry. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct KerfurHoldStatePayload;
}  // namespace coop::net

namespace coop::kerfur_hold_sync {

// Store the session and watch the Omega's three writers. Idempotent; from the load-window installs.
void Install(coop::net::Session* session);

// HOST: send the word of each Omega whose hold changed. CLIENT: retry the words that waited, after a bind, and keep each
// carrying copy's pivot in its hands. Every pump tick.
void Tick();

// HOST: every carrying Omega's word to the joiner, after its props and NPCs were told to it.
void SendJoin(int slot);

// A word the host's encoder could have written: host-range ids, finite and bounded offsets.
bool WellFormed(const coop::net::KerfurHoldStatePayload& p);

// CLIENT: the host's word for an Omega.
void OnState(const coop::net::KerfurHoldStatePayload& p);

// CLIENT: a prop's or an Omega's copy was bound: waiting words are tried at the next tick.
void OnPropBound(uint32_t eid);
void OnMirrorBound(uint32_t eid);

// CLIENT: the copy of this Omega ended: its word goes.
void OnMirrorEnded(uint32_t eid);

// The session ended: everything is forgotten.
void OnDisconnect();

}  // namespace coop::kerfur_hold_sync
