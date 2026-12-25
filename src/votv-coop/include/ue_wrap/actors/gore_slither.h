// ue_wrap/actors/gore_slither.h -- engine access for the goreSlither (npc_goreSlither_C and the classes below it).
// Engine-wrapper layer (principle 7): reflected reads, writes and calls, with no gameplay, network or coop state. Game
// thread. Implementation: src/ue_wrap/actors/gore_slither.cpp.

#pragma once

namespace ue_wrap::gore_slither {

// The class's `timeAnim`, the phase of the squirm its tick draws, set to a random place in 0..1 as the class's
// BeginPlay does, so two slithers do not squirm in step. False, and said, when the class has no such float. Game thread.
bool SeedSquirmPhase(void* slither);

}  // namespace ue_wrap::gore_slither
