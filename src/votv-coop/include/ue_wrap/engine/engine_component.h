// ue_wrap/engine/engine_component.h -- reading and writing an actor's components -- transforms,
// tick, visibility. Engine-wrapper layer (principle 7): each call marshals one UFunction call or
// one reflected field access, with no gameplay, network or coop state. Game thread unless a
// declaration says otherwise. Implementation: src/ue_wrap/engine/engine_component.cpp.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace ue_wrap::engine {

// A Character's CharacterMovementComponent (ACharacter::CharacterMovement); null when `characterPawn` is not a
// live Character or its movement does not read.
void* GetCharacterMovementComponent(void* characterPawn);

// The movement component's GravityScale. False for anything but a live Character or when the field does not resolve.
bool SetCharacterGravityScale(void* characterPawn, float scale);
bool ReadCharacterGravityScale(void* characterPawn, float& out);

// The UStaticMeshComponent subobject of `actor` (a reflection child walk); nullptr if none. Game
// thread.
void* GetStaticMeshComponent(void* actor);

// UActorComponent::SetComponentTickEnabled; the puppet's CMC is parked at spawn so it does not
// fight the pose drive. Game thread.
bool SetComponentTickEnabled(void* component, bool enabled);

// UActorComponent::SetTickableWhenPaused: a component that does not tick in a paused game (a skeletal mesh by default) takes
// no new pose there. Game thread.
bool SetTickableWhenPaused(void* component, bool tickable);

// UActorComponent::IsComponentTickEnabled; false when it does not read. Game thread.
bool IsComponentTickEnabled(void* component);

// USceneComponent world location (K2_GetComponentLocation) and forward vector; (0,0,0) on failure.
FVector GetComponentLocation(void* component);

// The same read that says when it did not happen: false on a null component or a call that failed, `out` then the
// world origin, an ordinary position the caller must not mistake for a place. Game thread.
bool TryGetComponentLocation(void* component, FVector& out);

// USceneComponent::K2_GetComponentScale: the component's world scale. False on a null component or a call that failed,
// `out` then the unit scale (a scale a spawn transform can carry). Game thread.
bool TryGetComponentWorldScale(void* component, FVector& out);

// USceneComponent::RelativeLocation, read raw at the sdk_profile.h offset: the Blueprint-authored
// value, stable once construction has run, where K2_GetComponentLocation is unsettled mid-init.
// (0,0,0) on null.
FVector GetComponentRelativeLocation(void* component);

// USceneComponent::K2_SetRelativeLocation (no sweep, a teleport): the component's own setter, which the engine runs on
// the component's own rules (a component that is not Movable refuses it after construction). False when `sceneComponent`
// is null or the call does not dispatch. Game thread.
bool SetComponentRelativeLocation(void* sceneComponent, const FVector& location);

// USceneComponent::K2_SetRelativeRotation, the same way. Game thread.
bool SetComponentRelativeRotation(void* sceneComponent, const FRotator& rotation);

// USceneComponent::RelativeRotation, read raw at the sdk_profile.h offset. False on a null component, `out` then zero.
bool TryGetComponentRelativeRotation(void* component, FRotator& out);

// USceneComponent::bAbsoluteRotation: whether the component's rotation ignores its parent's. The bit's place is
// reflected once. False on a null component or when the property does not resolve, `out` then untouched.
bool TryGetComponentRotationAbsolute(void* component, bool& out);

// A UParticleSystemComponent's `Template`, read raw at a reflection-resolved offset; the cue sync
// matches a live PSC to its cue by it, because the EX_CallMath spawn that created it is invisible
// to the detour. nullptr if unresolved.
void* GetParticleSystemTemplate(void* particleSystemComponent);

// SetVisibility(visible, propagate) + SetHiddenInGame(!visible, propagate): shows a remote pawn's
// body meshes (an unpossessed pawn never unhides them) or hides the orphan's editor visualisers.
// Pass propagate=false to hide a component whose children must stay visible (ACharacter::Mesh can
// be the body mesh's AttachParent). Game thread.
bool SetComponentVisible(void* component, bool visible = true, bool propagate = true);

// USceneComponent::IsVisible: whether the component is visible, its own flag and no parent's. False on a null or dead
// component and on a function that does not resolve (the three are not told apart). Game thread.
bool IsComponentVisible(void* component);

// A USceneComponent's own bVisible / bHiddenInGame flag. The byte and bit come from the property, resolved once on
// the USceneComponent class (every subclass shares the layout). False, with `out` untouched, on a null or dead
// component or a property that does not resolve. Game thread.
bool ReadComponentVisible(void* component, bool& out);
bool ReadComponentHiddenInGame(void* component, bool& out);

// UPrimitiveComponent::SetCastShadow: whether the component casts shadows from any light (the setter marks the
// render state dirty, which a bit write does not). False when the function does not resolve. Game thread.
bool SetComponentCastShadow(void* component, bool castShadow);

// A UPrimitiveComponent's three shadow flags: CastShadow, bCastDynamicShadow and bCastHiddenShadow, each read as
// ReadComponentVisible reads its bit. False, the outputs untouched, on a null or dead component or a flag that does
// not resolve. Game thread.
bool ReadComponentShadowFlags(void* component, bool& cast, bool& dynamic, bool& hidden);

// Force VisibilityBasedAnimTickOption = AlwaysTickPoseAndRefreshBones (a byte write; no setter
// exists): an unrendered remote body otherwise stops posing. Game thread.
bool SetAnimTickAlways(void* skeletalMeshComponent);

// The same byte read back (0 is AlwaysTickPoseAndRefreshBones). False, `out` untouched, on a null or dead component.
bool ReadAnimTickOption(void* skeletalMeshComponent, uint8_t& out);

// USkinnedMeshComponent::SetSkeletalMesh(NewMesh, bReinitPose=true), resolved on the owning class.
// Game thread.
bool SetSkeletalMesh(void* skeletalMeshComponent, void* skeletalMeshAsset);

// USkeletalMeshComponent::SetAnimClass: assign and instantiate an AnimBP class. Game thread.
bool SetAnimClass(void* skeletalMeshComponent, void* animBlueprintClass);

// UPrimitiveComponent::CreateDynamicMaterialInstance: the slot's MID, parented to `sourceMaterial`, else to its current
// material (a section made at run time has none, so it names one); overriding a texture parameter re-skins the slot with
// no cooked material (the skins,
// docs/players.md). Game thread.
void* CreateDynamicMaterialInstance(void* component, int32_t elementIndex, void* sourceMaterial = nullptr);

// UMaterialInstanceDynamic::SetTextureParameterValue; the kel body materials expose their diffuse
// as 'tex'. Game thread.
bool SetTextureParameterValue(void* materialInstanceDynamic, const wchar_t* paramName, void* texture);

// UMaterialInstanceDynamic::K2_GetTextureParameterValue: the texture the material holds under this name; null when it
// has no parameter of that name, or the call does not dispatch. Game thread.
void* GetTextureParameterValue(void* materialInstanceDynamic, const reflection::FName& param);

// UMaterialInstanceDynamic::SetScalarParameterValue. The name overload takes the parameter that
// is already an FName on the actor holding the material (grime's cleanParameter, which differs
// per subclass), so callers with one pass it through rather than re-interning a literal.
// Game thread.
bool SetScalarParameterValue(void* materialInstanceDynamic, const wchar_t* paramName, float value);
bool SetScalarParameterValue(void* materialInstanceDynamic, const reflection::FName& param, float value);

// UMaterialInstanceDynamic::K2_GetScalarParameterValue: the scalar the material holds now. False when the material
// is null, the name is NAME_None, or the call does not dispatch (the engine answers 0 for an unknown name, so a
// caller that must tell the two apart passes a name it knows the material has). Game thread.
bool GetScalarParameterValue(void* materialInstanceDynamic, const reflection::FName& param, float& out);

// UMaterialInstanceDynamic::K2_GetVectorParameterValue: the vector the material holds now, as a linear colour. False when
// the material is null or the call does not dispatch (the engine answers black for an unknown name). Game thread.
bool GetVectorParameterValue(void* materialInstanceDynamic, const wchar_t* paramName, FLinearColor& out);

// UMaterialInstanceDynamic::SetVectorParameterValue. False when the material is null or the call does not dispatch.
// Game thread.
bool SetVectorParameterValue(void* materialInstanceDynamic, const wchar_t* paramName, const FLinearColor& value);

// UStaticMeshComponent::SetStaticMesh, resolved on the owning class; recomputes bounds and
// collision. Rejects null: a caller that has failed to resolve a mesh and one that means "no mesh"
// pass the same argument, and blanking a component is the wrong answer to the first. Game thread.
bool SetStaticMesh(void* staticMeshComponent, void* staticMeshAsset);

// The same call with no mesh, which UE reads as "show nothing" -- the second of those two callers,
// saying so. Game thread.
bool ClearStaticMesh(void* staticMeshComponent);

// The StaticMesh a component holds, null for none. False, `mesh` null, when `component` is not a live static mesh
// component or its layout does not resolve: a caller asks this before it sets a mesh on a component it was handed.
// Game thread.
bool ReadStaticMesh(void* component, void*& mesh);

// USceneComponent::SetMobility (0 Static, 1 Stationary, 2 Movable). A runtime-spawned
// AStaticMeshActor defaults to Static, on which SetStaticMesh and SetActorLocation are silent
// no-ops, so a moving mirror must be Movable first. Game thread.
bool SetComponentMobility(void* sceneComponent, uint8_t mobility);

// UPrimitiveComponent::SetMaterial; null reverts the slot to the mesh asset's default, which is
// how the skin lanes drop an override. Game thread.
bool SetComponentMaterial(void* primitiveComponent, int32_t elementIndex, void* material);


// UActorComponent::K2_DestroyComponent (`contextObject` = the owning actor, for the engine's auth
// check). Game thread.
bool DestroyComponent(void* component, void* contextObject);

// UAudioComponent::Play: the component's sound, from `startTime` seconds in. False when `audio` is not
// live or the call does not dispatch. Game thread.
bool PlayAudioComponent(void* audio, float startTime = 0.f);

// UAudioComponent::IsPlaying: whether the component's sound is playing now. False when `audio` is not
// live, the call does not dispatch, or nothing plays. Game thread.
bool IsAudioComponentPlaying(void* audio);

// UPrimitiveComponent::IsOverlappingActor: whether `component` overlaps `actor` now. False when either is null or not
// live, the call does not dispatch, or nothing overlaps. Game thread.
bool IsOverlappingActor(void* component, void* actor);

// KismetSystemLibrary::GetComponentBounds: the world box of ONE component (a skeletal mesh's own, never the actor's capsule
// among its components). False when `component` is not live or the call does not dispatch. Game thread.
bool TryGetComponentBounds(void* component, FVector& outOrigin, FVector& outBoxExtent);

// UBoxComponent::GetScaledBoxExtent: the half extent of a box component at its scale, in its own axes. False when
// `box` is not live or is no box component. Game thread.
bool TryGetScaledBoxExtent(void* box, FVector& outHalfExtent);

}  // namespace ue_wrap::engine
