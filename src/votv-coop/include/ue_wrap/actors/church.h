// ue_wrap/actors/church.h -- the angry church (outsideChurch_C): its anger, its harvests and its eyes.
//
// `angry` and `harvests` are its saved state: its herb roll (trySpawnHerb, the host's) grows harvests and angers it,
// and its quartz check (checkQuartz) spends them and calms it; updEyes shows both on its eyes. Game thread.
#pragma once

#include <cstdint>

namespace ue_wrap::church {

// The level's angry church, or null.
void* Find();

// Its `angry` and `harvests`. False when either cannot be read.
bool Read(void* church, bool& angry, int32_t& harvests);

// Writes both and runs its own updEyes. False when a field or the function is missing.
bool WriteAndShow(void* church, bool angry, int32_t harvests);

}  // namespace ue_wrap::church
