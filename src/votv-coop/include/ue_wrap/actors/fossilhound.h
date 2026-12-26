// ue_wrap/actors/fossilhound.h -- engine access for the fossilhound (fossilhound_C). What a client does for its
// mirror of one, whose own Blueprint graph is refused: the part of BeginPlay that is presentation past the mesh's
// parent and the animation instance (ue_wrap/actors/creature_body takes those), which is that instance's owner and
// the start of the per-viewer loop the class runs from the local camera. Engine-wrapper layer (principle 7):
// reflected reads, writes and calls, with no gameplay, network or coop state. Game thread. Implementation:
// src/ue_wrap/actors/fossilhound.cpp.

#pragma once

#include <cstdint>

namespace ue_wrap::fossilhound {

// The entry of the class's event graph that runs the per-viewer loop: the camera-distance test and the event
// count it moves, which re-enters itself on a 0.25 s delay. A cooked byte offset, so a game update moves it.
inline constexpr int32_t kPerViewerEntry = 2723;

// The AnimBP the class's BeginPlay keeps in `anim`.
inline constexpr const wchar_t* kAnimClass = L"fossilhound_Skeleton_AnimBlueprint_C";

// BeginPlay's presentation past its mesh and its `anim`, reproduced in its order: `anim.owner` set to the hound when
// `anim` holds an instance, then the graph entered at kPerViewerEntry. True when every step ran; false, and said once
// per class, when one did not resolve or its call faulted (the later steps still run). `ownBeginPlayRan` is true for a
// hound whose own BeginPlay ran (a twin the save loaded): its loop is already running, so the graph is not entered a
// second time, and that is said once. Game thread.
bool ApplyBeginPlayPresentation(void* hound, bool ownBeginPlayRan);

// The hound's SpringArm component, which carries its mesh (BeginPlay attaches the mesh to it, and the graph's tick
// turns it toward the velocity), or null. Game thread.
void* SpringArm(void* hound);

}  // namespace ue_wrap::fossilhound
