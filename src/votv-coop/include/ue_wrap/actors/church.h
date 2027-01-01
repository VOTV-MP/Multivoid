// ue_wrap/actors/church.h -- the angry church (outsideChurch_C): its anger, its harvests, its eyes and its scream.
//
// `angry` and `harvests` are its saved state: each of its herbs that is picked adds a harvest and the eighth angers it
// (harvestedHerb), its quartz check spends them and calms it at none (checkQuartz); updEyes shows both on its eyes. Game
// thread.

#pragma once

#include <cstdint>

namespace ue_wrap::church {

// The world's angry church, or null.
void* Find();

// Its `angry` and `harvests`. False when either cannot be read.
bool Read(void* church, bool& angry, int32_t& harvests);

// Writes both fields, showing nothing. False when a field is missing.
bool Write(void* church, bool angry, int32_t harvests);

// Runs its own updEyes. False when the call did not run.
bool ShowEyes(void* church);

// The scream a harvest that leaves it angry plays, in 2D at this machine's player (`worldContext`). False while the
// sound is not there.
bool PlayScream(void* worldContext);

// [dev] A drill's calls of the church's own verbs, and its `striked`. Each false when it did not run or cannot be read.
bool CallHarvestedHerb(void* church);
bool CallLightningStrike(void* church);
bool ReadStriked(void* church, bool& striked);

}  // namespace ue_wrap::church
