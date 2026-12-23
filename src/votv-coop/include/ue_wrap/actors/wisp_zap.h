// ue_wrap/actors/wisp_zap.h -- engine access for the Thunder Wisp's zap (hoelUfoAttack_C): the actor HoelUfo_C's attackBeam
// spawns with its `target` written before FinishSpawningActor, whose BeginPlay draws the beam to the target's bounds,
// plays its thunder and ignites, damages and pushes what it struck. Engine-wrapper layer (principle 7): reflected calls,
// no gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/actors/wisp_zap.cpp.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::wisp_zap {

inline constexpr const wchar_t* kZapClass = L"hoelUfoAttack_C";

// True iff `obj` is a hoelUfoAttack_C.
bool IsZap(void* obj);

// A zap at `from` whose target is a TargetPoint at `to` (ended 3 s on by its lifespan): its BeginPlay draws the beam and
// plays the thunder, and its ignite and damage find no object to cast. The new zap, or null. Game thread.
void* SpawnShow(const FVector& from, const FVector& to);

}  // namespace ue_wrap::wisp_zap
