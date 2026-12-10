// coop/net/ragdoll_pose_clamp.h -- the receive caps of a ragdoll pose's two velocities (protocol.h kMaxRagdollLinVelCms and
// kMaxRagdollAngVelDeg), applied on the net thread before the pose is stored. Both values are written into PhysX by a displayed
// fall, so a vector over its cap is scaled down to the cap, direction kept, and the pose is KEPT: its position still places the
// fallen peer, and a peer whose pelvis turns past the display bound is a fast fall, not a lost one.
//
// Counted per cap over all slots, said once per slot and cap for each session and totalled in the stop line; the counters are
// re-armed at the session's start. Net thread writes, any thread reads.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net::ragdoll_pose_clamp {

enum class Cap : int { Linear = 0, Angular = 1 };

// Scale `pose`'s linear and angular velocity vectors down to their caps when over. `slot` is the origin slot, for the line.
void Apply(int slot, RagdollPoseSnapshot& pose);

// How many poses of this session had that cap's vector scaled down, over all slots.
uint32_t Clamped(Cap cap);

// A new session: the counters and the said-once slots start over, and the ragdoll drill's two reds (ragdoll_drill_no_clamp,
// ragdoll_drill_cap_low) are read.
void ResetSession();

}  // namespace coop::net::ragdoll_pose_clamp
