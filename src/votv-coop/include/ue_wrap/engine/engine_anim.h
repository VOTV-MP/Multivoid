// ue_wrap/engine/engine_anim.h -- a skeletal mesh component's animation instance, and what it plays. Engine-wrapper
// layer (principle 7): reflected UFunction calls and reads at engine offsets, with no gameplay, network or coop state.
// Game thread. Implementation: src/ue_wrap/engine/engine_anim.cpp.

#pragma once

namespace ue_wrap::anim {

// Whether any montage is playing on `skeletalMeshComponent`'s animation instance: USkeletalMeshComponent::GetAnimInstance,
// then UAnimInstance::Montage_IsPlaying with a null montage, which the engine's header documents as asking for any (not
// read in this tree; no rig arm reads it against a playing montage). False on a
// null or dead component, a component with no animation instance, or a function that does not resolve (the three are not
// told apart). Game thread.
bool IsAnyMontagePlaying(void* skeletalMeshComponent);

// The animation instance of `skeletalMeshComponent` (USkeletalMeshComponent::GetAnimInstance), when live; null on a
// null or dead component, a component with no instance, or a function that does not resolve. Game thread.
void* AnimInstanceOf(void* skeletalMeshComponent);

// An ACharacter's own mesh component, and the animation instance a skeletal mesh component runs now, each read at its
// offset with no engine call, so it is cheap enough to ask after every run of a graph. Null when absent or dead.
void* CharacterMesh(void* character);
void* RunningAnimInstance(void* skeletalMeshComponent);

}  // namespace ue_wrap::anim
