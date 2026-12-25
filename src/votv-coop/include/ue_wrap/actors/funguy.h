// ue_wrap/actors/funguy.h -- engine access for the Duende (npc_funguy_C). Engine-wrapper layer (principle 7):
// reflected reads, writes and calls, with no gameplay, network or coop state. Game thread. Implementation:
// src/ue_wrap/actors/funguy.cpp.

#pragma once

namespace ue_wrap::funguy {

// The class's `i`, the steps left until the one that bears a mushroom spawner, set to the most an int holds: every
// step still plays its sound and counts down, and the count never reaches zero. False, and said, when the class has no
// such int. Game thread.
bool HoldStepCount(void* funguy);

}  // namespace ue_wrap::funguy
