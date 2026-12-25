// ue_wrap/engine/engine_pose_follower.h -- a second skeletal mesh worn over a body: it has no animation of its own and takes
// each bone from the body, by name (USkinnedMeshComponent::SetMasterPoseComponent, as the game's kerfurOmega.updateDrip
// dresses a kerfur). Engine-wrapper layer (principle 7). Game thread.
// Implementation: src/ue_wrap/engine/engine_pose_follower.cpp.

#pragma once

namespace ue_wrap::engine {

// Adds a skeletal mesh component showing `mesh` to `actor`, with no collision, attached to `leader`, and posed by
// it. Null when a call did not resolve or run; nothing stays on the actor then.
void* AddPoseFollower(void* actor, void* leader, void* mesh);

// Whom a component is drawn for: a player's body is two meshes, one for their own eyes and one for everybody else's. False when
// it did not read.
bool ReadSight(void* component, bool& ownerNoSee, bool& onlyOwnerSee);

// Shows `follower` to those who see `leader`. Says in the log what was not copied.
void CopySight(void* leader, void* follower);

// One step of the follower's look, for every tick: drawn while `leader` is, with its shadow flags. The game hides a body's
// meshes one by one through several native calls nothing announces, and a hidden parent does not hide what is attached to it,
// so the state is read. Writes on a change only.
void FollowLeader(void* follower, void* leader);

}  // namespace ue_wrap::engine
