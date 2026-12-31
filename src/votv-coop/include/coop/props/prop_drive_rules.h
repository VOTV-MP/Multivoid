// coop/props/prop_drive_rules.h -- the send and rest rules of a driven prop, one rule for both authors.
//
// The host's driven rows (prop_drive_host) and a client that syncs a prop its interaction moves
// (prop_syncer_client) publish a pose when it moved past the same epsilons and end the drive when the
// body rested for the same time, so neither author carries a copy of the other's numbers.

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"  // RotatorAngleDeg

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace coop::prop_drive_rules {

// A pose goes out when it moved past these since the last one that went out, so a creeping body
// still steps and a resting one costs one pose a second (kStillAgainMs). One threshold on every axis, where MTA's
// unoccupied syncer (reference/mtasa-blue/Client/mods/deathmatch/logic/CUnoccupiedVehicleSync.cpp)
// holds x/y to FLOAT_EPSILON in WriteVehicleInformation and z to 0.1 -- 1.2 for a boat riding
// waves -- because z is where a parked vehicle is noisy; a prop on a floor has no such axis.
constexpr float kSendEpsCm  = 0.5f;
constexpr float kSendEpsDeg = 0.5f;
// A released prop that has not moved past the epsilons for this long has rested: the end edge.
constexpr uint64_t kRestMs = 500;
// A prop that has rested that long is read at 4 Hz, the hook lane's own resting cadence, instead
// of two dispatches per tick: an anchored tie holds a resting prop for as long as the hook stands.
constexpr uint64_t kRestProbeMs = 250;
// The host's open row on a still body says its pose again this often. A pose is a datagram: one that was lost, or that
// reached a client still authoring the prop, would leave that client's copy to its own physics until the body moves.
constexpr uint64_t kStillAgainMs = 1000;
// A still row of a world event (CoastCause::Event) says it this seldom: hundreds can stand still at once, and at the
// interval above their words would take half of the rows a second from the moving ones.
constexpr uint64_t kEventStillAgainMs = 5000;
// A velocity below this at the end goes out as zero: assigning a velocity wakes a body at rest.
constexpr float kRestVelCmS = 1.0f;
// A syncing client sends its prop's pose at most this often; the host sizes its late-syncer window by it. 25 ms
// is 40 Hz, the ATV's kStreamBudget refill, so the host's burst of 16 absorbs the jitter of a send at this rate.
// MTA's default is a row every 400 ms carrying the move and turn speed (CMainConfig.cpp:1513); ours carry the pose and the
// velocity at 40 Hz because the receiver lerps to the pose and the velocity serves the host's takeover of a thrown prop.
constexpr uint64_t kClientDriveSendMs = 25;
// How many props may coast with no verb's claim: one bound for a born prop's fall, a hand's let-go and a body's push, so
// the per-tick reads of the coasting rows stay bounded. A coast asked past it is refused and counted
// (prop_drive_host::CoastCapReached).
constexpr size_t kMaxCoasting = 32;
// The last rows of that bound a born prop's fall may not take: a let-go and a body's push still coast when a pile of births
// (a spawn-menu pile, an event's debris) stands at the births' own bound, kMaxCoasting less this.
constexpr size_t kCoastPushReserve = 8;

// The boot selftest of MovedPastEps and the angle it measures by: a still prop on its side is no turn, a real turn reads
// as its angle.
bool RunTurnSelftest();

// True when a pose moved past the send epsilons since `sentLoc`/`sentRot`, the last one that went out: any axis of the
// location, or the angle between the two turns, never a difference of their axes: a prop lying at pitch -90 has one pose
// for every yaw and roll of the same sum, and the game reads it back with another pair from one read to the next.
inline bool MovedPastEps(const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot,
                         const ue_wrap::FVector& sentLoc, const ue_wrap::FRotator& sentRot) {
    if (std::fabs(loc.X - sentLoc.X) > kSendEpsCm) return true;
    if (std::fabs(loc.Y - sentLoc.Y) > kSendEpsCm) return true;
    if (std::fabs(loc.Z - sentLoc.Z) > kSendEpsCm) return true;
    return ue_wrap::engine::RotatorAngleDeg(rot, sentRot) > kSendEpsDeg;
}

}  // namespace coop::prop_drive_rules
