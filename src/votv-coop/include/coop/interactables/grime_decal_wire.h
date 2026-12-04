// coop/interactables/grime_decal_wire.h -- the receive boundary of the grime decal wire: GrimeState's GrimeChange, DecalBind
// and DecalDrainDone. The dispatcher (coop/dispatch/event_dispatch_state) asks it before any row reaches a lane, so a row it
// refuses creates no state. Every refusal is counted by sender slot and said once per window (coop/net/refusal_tally.h).
// Gameplay layer (principle 7): no engine reads, wire values only. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>

namespace coop::grime_decal_wire {

// A GrimeChange from `senderSlot`: its op is known; kFall, kEnd and kAnswer come from the host (slot 0) and only to a client,
// kAsk only to the host and from a client; its eid is a host-range id; its value is a finite dirt from 0 to kGrimeDirtMax.
bool AdmitChange(const coop::net::GrimeChange& change, uint8_t senderSlot, bool hostRole);

// DEV-DRILL ONLY: the changes of op `op` AdmitChange has refused since the process began because their sender's role does not send
// that op (a client's kEnd, which only the host sends). The hostile drill's grime_gone arm reads it. Game thread.
uint32_t RoleRefusals(uint8_t op);

// A DecalBind: from the host alone, to a client; a host-range eid; twins of 1 or more; a finite location within the world
// bound; a finite value from 0 to kGrimeDirtMax; an orientation whose squared norm is within 0.9 to 1.1 of 32767 squared.
bool AdmitBind(const coop::net::DecalBindPayload& bind, uint8_t senderSlot, bool hostRole);

// A DecalDrainDone: from the host alone, to a client.
bool AdmitDrainDone(uint8_t senderSlot, bool hostRole);

// The orientation a bind carries: NormalizeQuat, each part times 32767 and rounded.
void PackQuat(const float in[4], int16_t out[4]);

// A grime decal's place as the bind names it: its class hash and its location's float bits, equal on two peers wherever both took
// the decal from the same save or the same spill word.
struct PlaceKey {
    uint32_t cls, x, y, z;
    bool operator==(const PlaceKey& o) const { return cls == o.cls && x == o.x && y == o.y && z == o.z; }
};
struct PlaceKeyHash {
    size_t operator()(const PlaceKey& k) const;
};

// Brings the quaternion (x y z w) to unit length with w not negative (q and -q are one orientation); one of no length becomes
// the identity.
void NormalizeQuat(float q[4]);

// The quaternion a bind carries back, re-normalized.
void UnpackQuat(const int16_t in[4], float out[4]);

// |dot| of two unit quaternions: 1 for one orientation however it is written.
float QuatAbsDot(const float a[4], const float b[4]);

// Closes a window of refusals past its span; called every net-pump tick. Clear says an open window's sum now (the session's end).
void Flush();
void Clear();

}  // namespace coop::grime_decal_wire
