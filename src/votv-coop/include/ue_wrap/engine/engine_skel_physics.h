// ue_wrap/engine/engine_skel_physics.h -- a skeletal mesh component's own physics: its physics asset,
// whole-body simulation, collision responses, and the attach and detach of the component itself.
// Engine-wrapper layer (principle 7): each call marshals one UFunction call or one reflected field
// access, with no gameplay, network or coop state. Every UFunction is found by dispatch on the
// component's own class (a Blueprint subclass of the engine class resolves too); a call that did not
// resolve or run returns false and changes nothing. Game thread only.
// Implementation: src/ue_wrap/engine/engine_skel_physics.cpp.

#pragma once

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace ue_wrap::engine {

// USkinnedMeshComponent::PhysicsAssetOverride, read from the live property offset; null when unset,
// unreadable or dead.
void* GetPhysicsAssetOverride(void* skinnedComponent);

// USkinnedMeshComponent::SetPhysicsAsset(asset, forceReInit): the override, which null clears.
bool SetSkeletalPhysicsAsset(void* skinnedComponent, void* physicsAsset, bool forceReInit);

// USkeletalMeshComponent::SetAllBodiesSimulatePhysics.
bool SetAllBodiesSimulate(void* skeletalComponent, bool simulate);

// A component's world transform (K2_GetComponentToWorld), scale included. False when the call did not run, `out` then
// identity.
bool ReadComponentWorldTransform(void* sceneComponent, FTransform& out);

// Where an attached spawn (UGameplayStatics::Spawn*Attached) on `sceneComponent` starts, by its EAttachLocation: 0 takes
// `place` as an offset in the component's frame, 1 as a world point already, the snapping ones start at the component
// itself. `place` goes in as the call's Location and comes out a world point. The call's socket is not read: the one
// creature graph that spawns a sound this way names none. False: the component is null or gone, when the engine spawns
// nothing, or its transform did not read.
bool AttachedSpawnPlace(void* sceneComponent, uint8_t locationType, FVector& place);

// UPrimitiveComponent::IsAnyRigidBodyAwake; false when the call did not run, `awake` then false.
bool ReadAnyBodyAwake(void* primitiveComponent, bool& awake);

// The collision response of a primitive component, ECollisionResponse (0 ignore, 1 overlap, 2 block):
// to one ECollisionChannel (0 WorldStatic, 1 WorldDynamic, 2 Pawn...). The read returns -1 when it
// did not run.
bool SetCollisionResponseToChannel(void* primitiveComponent, uint8_t channel, uint8_t response);
int GetCollisionResponseToChannel(void* primitiveComponent, uint8_t channel);

// The FName of a bone, interned once; false when the name could not be made. The overloads
// below that take the FName skip the per-call name lookup, for a caller that reads or writes one bone on every packet.
bool InternBoneName(const wchar_t* boneName, reflection::FName& out);

// UPrimitiveComponent::GetPhysicsLinearVelocity of one bone's body, cm/s; false when the call did not
// run (the velocity is then zero).
bool ReadBodyLinearVelocity(void* primitiveComponent, const wchar_t* boneName, FVector& velocity);
bool ReadBodyLinearVelocity(void* primitiveComponent, const reflection::FName& bone, FVector& velocity);

// UPrimitiveComponent::IsSimulatingPhysics(BoneName): whether that bone's own body simulates (false for a bone with no body). False
// when the call did not run, `simulating` then false.
bool ReadBodySimulating(void* primitiveComponent, const wchar_t* boneName, bool& simulating);

// UPrimitiveComponent::SetPhysicsLinearVelocity on one bone's body, cm/s, replacing the body's own velocity
// (bAddToCurrent false); the other bodies keep theirs. False when the call did not run.
bool WriteBodyLinearVelocity(void* primitiveComponent, const wchar_t* boneName, const FVector& velocity);
bool WriteBodyLinearVelocity(void* primitiveComponent, const reflection::FName& bone, const FVector& velocity);

// USceneComponent::K2_DetachFromComponent, every rule KeepWorld: the component stays where it is.
bool DetachComponentKeepWorld(void* sceneComponent);

// K2_AttachToComponent to `parent`, no socket: the location and the rotation snap to it (set the wanted relative ones after),
// the scale is kept. A remote player's Mesh is drawn at 0.9 of its size, and a snapped scale would leave it at full size.
bool AttachComponentSnapToTarget(void* sceneComponent, void* parent);

// K2_AttachToComponent to `parent`, no socket, every rule KeepRelative: the component's relative transform is its own
// still, now measured from `parent`; `weld` is the call's bWeldSimulatedBodies.
bool AttachComponentKeepRelative(void* sceneComponent, void* parent, bool weld);

// A scene component's AttachParent, read raw; null when unattached, dead or unreadable.
void* GetComponentAttachParent(void* sceneComponent);

// RelativeLocation and RelativeRotation, read raw (the pair the engine keeps beside the parent link).
bool GetComponentRelativeTransform(void* sceneComponent, FVector& loc, FRotator& rot);

// K2_SetRelativeLocationAndRotation with no sweep and a teleport.
bool SetComponentRelativeTransform(void* sceneComponent, const FVector& loc, const FRotator& rot);

// K2_SetWorldLocation with no sweep and a teleport: the component's world location moves, its rotation stays.
bool SetComponentWorldLocation(void* sceneComponent, const FVector& location);

}  // namespace ue_wrap::engine
