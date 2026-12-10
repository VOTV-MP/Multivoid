// coop/dev/director/goal_stand.h -- the stage's anchor near the goal: a checked stand (stand_check.h) on the walker's
// way to the goal, about 10 m of route short of it. A walk of tens of metres then starts there and still walks its
// last stretch, so the arrival, the reach and the walk machinery are exercised, but not the whole way. Dev only; game
// thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::director {

// The route from the goal toward the walker (the NavMesh route read from its goal end, so its first metres are
// exact however long the whole way is), walked from the goal for `backCm` of route (10 m unless asked), then 1 m
// nearer, 1 m further, 2 m nearer and 2 m further; the first of those points whose stand passes CheckedStand is `*out`,
// the capsule's centre. False, `*why` naming the cause (static text), when the goal has no route, its route is shorter
// than that, or no point passes.
bool GoalStand(void* walker, const ue_wrap::FVector& from, const ue_wrap::FVector& goal, ue_wrap::FVector* out,
               const char** why, float backCm = 1000.f);

}  // namespace coop::director
