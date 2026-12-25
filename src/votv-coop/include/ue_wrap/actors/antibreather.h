// ue_wrap/actors/antibreather.h -- engine access for the antibreather (antibreather_C and the classes below it).
// Engine-wrapper layer (principle 7): reflected reads, writes and calls, with no gameplay, network or coop state. Game
// thread. Implementation: src/ue_wrap/actors/antibreather.cpp.

#pragma once

namespace ue_wrap::antibreather {

// The AnimBP the class's BeginPlay keeps in `anim`, whose blend its tick writes.
inline constexpr const wchar_t* kAnimClass = L"antibreather_LOW_test_Skeleton_AnimBlueprint_C";

// BeginPlay's presentation past its mesh and its `anim` (ue_wrap/actors/creature_body): the 0.25 s looping timer of
// `checkVisible`, the per-viewer test and its event count, and, in the Halloween mode, the pumpkin `pup` shown. True
// when every step ran; false, and said once per step, when one did not. Game thread.
bool ApplyBeginPlayPresentation(void* antibreather);

}  // namespace ue_wrap::antibreather
