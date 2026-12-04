// coop/interactables/grime_decal_wire.h -- the receive boundary of the grime decal wire: GrimeState's GrimeChange, DecalBind
// and DecalDrainDone. The dispatcher (coop/dispatch/event_dispatch_state) asks it before any row reaches a lane, so a row it
// refuses creates no state. Every refusal is counted by sender slot and said once per window (coop/net/refusal_tally.h).
// Gameplay layer (principle 7): no engine reads, wire values only. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::grime_decal_wire {

// A GrimeChange from `senderSlot`: its op is known; kFall, kEnd and kAnswer come from the host (slot 0) and only to a client,
// kAsk only to the host and from a client; its eid is a host-range id; its value is a finite dirt from 0 to kGrimeDirtMax.
bool AdmitChange(const coop::net::GrimeChange& change, uint8_t senderSlot, bool hostRole);

// A DecalBind: from the host alone, to a client; a host-range eid; twins of 1 or more; a finite location within the world
// bound; a finite value from 0 to kGrimeDirtMax; an orientation whose squared norm is within 0.9 to 1.1 of 32767 squared.
bool AdmitBind(const coop::net::DecalBindPayload& bind, uint8_t senderSlot, bool hostRole);

// A DecalDrainDone: from the host alone, to a client.
bool AdmitDrainDone(uint8_t senderSlot, bool hostRole);

// The orientation a bind carries: the quaternion (x y z w) brought to unit length, w made not negative (q and -q are one
// orientation), each part times 32767 and rounded. A quaternion of no length is the identity.
void PackQuat(const float in[4], int16_t out[4]);

// Closes a window of refusals past its span; called every net-pump tick. Clear says an open window's sum now (the session's end).
void Flush();
void Clear();

}  // namespace coop::grime_decal_wire
