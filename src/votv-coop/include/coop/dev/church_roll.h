// coop/dev/church_roll.h -- [dev] the outside church's lightning roll, called by a drill as its storm timer calls it.

#pragma once

namespace coop::dev::church_roll {

// The world's outside church, null when none stands. Game thread, as every call here.
void* Church();

// Its two storm flags; false when either does not read.
bool ReadStorm(void* church, bool& superstorm, bool& angry);

// One roll with the storm flag up for this one call, so its chance is sure. False when it could not be called; a roll the
// script gate refused counts as called.
bool RollInStorm(void* church);

// The lightning analyzers alive in the world: a roll that ran bears one, unless its point has no ground under it.
int CountAnalyzers();

}  // namespace coop::dev::church_roll
