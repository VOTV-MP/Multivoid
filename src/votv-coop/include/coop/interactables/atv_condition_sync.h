// coop/interactables/atv_condition_sync.h -- the ATV CONDITION lane: the syncer's
// tires/spare/dirt/fuel/health ride the AtvState payload's condition block, and a mirror is
// OVERWRITTEN from the syncer, re-deriving visuals through the game's own per-facet reducers
// on change edges. The impulse neuter makes that safe -- a mirror's own accrual is held at
// zero, so an overwrite cannot race an irreversible act.
//
// AUTHORITY: accumulators apply from the syncer the host assigned; PRESENCE (tiresMask, hasSpare) is
// the host's own copy's on every block the host sends, its re-send of a syncer's included, and a
// client syncer takes it too (TakeHostParts). Every change of a part is the host's to run
// (atv_part_intent), since a client's part births cannot travel: a wheel knocked off a syncer's copy
// is asked of the host. A client's block that shows other parts changes nothing and is answered by a stamp.
//
// EDGES: change groups run against a LAST-EXPRESSED baseline, seeded from the ACTOR at first apply and advanced only when a
// verb runs: the last packet would starve updDirt, a zero seed would fire updTires's BreakConstraint x8 on a settled rig.
// Presence is held against the actor too, since a copy can change without the baseline.

#pragma once

#include <cstdint>

namespace coop::net { struct AtvStatePayload; }
namespace coop::atv_sync { struct AtvEntry; }

namespace coop::atv_condition_sync {

// Fill the payload's condition block from the live actor. Sets tiresValid=1 on a complete
// read; leaves the memset ZEROS and tiresValid=0 when the actor cannot be read, since mask 0
// is the LEGAL all-ejected state and absence needs its own bit. Logs the first failure once.
// Game thread, like everything here.
void FillPayload(void* actor, coop::net::AtvStatePayload& p);

// The copy's charge as a block carries it, rounded up to a tenth; -1 with no battery fitted. Game thread.
float WireCharge(void* actor);

// Apply a received condition block to this entry's actor. `fromHost` is whether the datagram's sender is the
// host: a block that is not is clamped to the game's domains and its presence compared, never consumed; the scalars of a
// part the two copies do not both hold stay the host's.
// Honors tiresValid, the skipTireUpdate defer guard, and the last-expressed change edges. Fuel and health follow the
// host's copy (atv_host_sync.h): on the host a client syncer's block lowers them, to the lower of the host's and its own,
// only when its ackSeq is the ATV's current state sequence, and `checkIfRunout` then runs on the host's copy; on a client
// the host's block sets them unless the ATV's open-request gate is shut, and its ackSeq is recorded as applied. Game thread.
void ApplyPayload(coop::atv_sync::AtvEntry& e, const coop::net::AtvStatePayload& p, bool fromHost);

// CLIENT, a block of the host's own copy for an ATV this machine syncs: of its condition only the parts are taken, which
// wheels are on, whether the box holds a spare, and the scalars of a part that came or went, since every change of a part
// is the host's (atv_part_intent). Game thread.
void TakeHostParts(coop::atv_sync::AtvEntry& e, const coop::net::AtvStatePayload& p);

// Idle-syncer change-gate term: true when the payload's condition block differs from the
// last block this entry actually SENT (or nothing was ever sent). NoteSent records a send.
bool CondChangedSinceLastSend(const coop::atv_sync::AtvEntry& e,
                              const coop::net::AtvStatePayload& p);
void NoteSent(coop::atv_sync::AtvEntry& e, const coop::net::AtvStatePayload& p);

// Apply-site counters: OURS, and blind by construction to the game's own processKeys and
// native reducer calls.
struct Counters {
    unsigned long long applied = 0;            // condition blocks applied (fields written)
    unsigned long long updTiresCalled = 0;
    unsigned long long updDirtCalled = 0;
    unsigned long long updSpareCalled = 0;
    unsigned long long updHealthCalled = 0;
    unsigned long long presenceSkippedDiffering = 0;  // non-host presence that DIFFERED (a block on its way counts)
    unsigned long long deferred = 0;           // applies that deferred verbs (skipTireUpdate)
    unsigned long long invalidBlocks = 0;      // tiresValid==0 received
};
Counters ReadCounters();

}  // namespace coop::atv_condition_sync
