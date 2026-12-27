// ue_wrap/engine/engine_attach.h -- attaching and detaching actors, and the root-body physics that
// follows from it. Engine-wrapper layer (principle 7): each call marshals one UFunction call or
// one reflected field access, with no gameplay, network or coop state. Game thread unless a
// declaration says otherwise. Implementation: src/ue_wrap/engine/engine_attach.cpp.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <vector>

namespace ue_wrap::engine {

// Attach `actor` to `component` at a socket, SnapToTarget (the Killer Wisp grab-hold);
// DetachActorFromParent reverses it. True when `actor`'s root reads `component` back as its parent. Game thread.
bool AttachActorToComponentSocket(void* actor, void* component, const wchar_t* socket);

bool DetachActorFromParent(void* actor);

// Attach `actor`'s root to `component` through AActor::K2_AttachToComponent, every rule KeepWorld, no socket; `weld`
// is the call's bWeldSimulatedBodies. True when `actor`'s root reads `component` back as its parent. Game thread.
bool AttachActorToComponentKeepWorld(void* actor, void* component, bool weld);

// Attach `actor`'s root to `parent`'s root through AActor::K2_AttachToActor, every rule KeepWorld (the actor stays
// where it is and follows `parent` from there), no socket; `weld` is the call's bWeldSimulatedBodies. True when `actor`
// reads `parent` back as the actor it is attached to; false for a dead actor or parent, an unresolved function, a call
// that did not run or an attach the engine refused. DetachActorFromParent reverses it. Game thread.
bool AttachActorToActorKeepWorld(void* actor, void* parent, bool weld);

// AActor::GetAttachParentActor: the actor `actor`'s root is attached to, or null in `parent` when it is attached to
// none. False when the read did not run (`parent` is null then too). Game thread.
bool GetAttachParentActor(void* actor, void*& parent);

// A Character attached to an actor: the Character, its CharacterMovementComponent, and the component that
// movement moves (UpdatedComponent, its capsule). A field that does not read is null.
struct AttachedCharacter {
    void* character = nullptr;
    void* movement = nullptr;
    void* updated = nullptr;
};

// Up to `max` Characters attached to `actor`, into `out`; returns how many. Found as AActor::GetAttachedActors
// finds attached actors: down the AttachChildren of `actor`'s own components from its root, where a child
// another actor owns names that actor, whose own attachments are not walked. Game thread.
int AttachedCharactersOf(void* actor, AttachedCharacter* out, int max);

// `actor`'s root component (a USceneComponent*) through AActor::K2_GetRootComponent; null for a dead actor, a call
// that did not run or a dead root. Game thread.
void* RootComponentOf(void* actor);
// The actor's root pose read from memory (AActor::RootComponent, then the root's RelativeLocation and
// RelativeRotation), with no UFunction call. True only when the root resolves and its AttachParent is null,
// where the relative pose is the world pose; false otherwise (the caller reads through the engine). The offsets
// are resolved once and cached; one that does not resolve is logged once and makes every call false. Game thread.
bool TryGetRootPoseRaw(void* actor, FVector& loc, FRotator& rot);

// The location form of TryGetRootPoseRaw, over the same members and the same conditions. Game thread.
bool TryGetRootLocationRaw(void* actor, FVector& loc);

// ---- Generic actor root-physics substrate ----
// The root component through K2_GetRootComponent, never the Aprop_C mesh offset, so they work on the
// non-Aprop_C trash clump. Each body call answers only a live primitive root and refuses any other (false,
// zero, null), as engine_physics does; SetActorRootMovable takes any root. Game thread.

// SetSimulatePhysics on the root primitive: freeze a held mirror, thaw it on release.
bool SetActorSimulatePhysics(void* actor, bool simulate);

// Force the root component Movable: a Static root silently ignores SetActorLocation (the call still
// returns true), and a save-loaded chipPile rests at Static.
bool SetActorRootMovable(void* actor);

// SetCollisionEnabled on the root (0 None, 1 QueryOnly, 2 PhysicsOnly, 3 QueryAndPhysics); a thrown
// mirror needs 3 to land.
bool SetActorRootCollisionEnabled(void* actor, uint8_t collisionType);

// The root primitive's GetCollisionEnabled (0 None, 1 QueryOnly, 2 PhysicsOnly, 3 QueryAndPhysics; the actor's own
// collision flag is folded in by the engine), or -1 when the root is not a primitive or the call did not run.
int GetActorRootCollisionEnabled(void* actor);

// GetCollisionEnabled and SetCollisionEnabled on one primitive component, as the root forms above (-1 / false for
// anything that is not a live primitive component).
int GetComponentCollisionEnabled(void* component);
bool SetComponentCollisionEnabled(void* component, uint8_t collisionType);

// UPrimitiveComponent::GetCollisionObjectType, the ECollisionChannel the component answers as (0 WorldStatic, 1 WorldDynamic,
// 2 Pawn, 3 Visibility, 4 Camera, 5 PhysicsBody...); -1 for anything that is not a live primitive component or when the call did not run.
int GetComponentCollisionObjectType(void* component);

// UPrimitiveComponent::SetCollisionObjectType (Engine.hpp:17390, param `Channel`): the channel the component answers as. The
// component's responses are kept; false for anything that is not a live primitive component or when the call did not run.
bool SetComponentCollisionObjectType(void* component, uint8_t channel);

// `actor`'s OWN primitive components, root first: the root and every component below it in the attach tree, at any
// depth, that the actor owns (OuterOf == actor). A component another actor owns (an attached actor's) is neither
// listed nor descended. `out` is cleared and filled; returns the count, 0 for a dead actor or a root that is not a
// primitive, and -1 when one of the walk's bounds would leave the list partial. The list holds every primitive the
// walk found: the walk's bound of components visited limits it. Game thread.
// `stop` says why the walk ended: which bound a -1 reached (None for a complete walk, a dead actor or a root that is not
// a primitive), that bound's value, and the counts at the moment it was reached: primitives listed, components
// visited, and the largest AttachChildren count read.
enum class WalkBound : uint8_t {
    None,
    ComponentsVisited,    // the walk's bound of components visited
    ChildrenPerComponent, // one AttachChildren count past the bound, which is not a count
    PendingStack,         // more components waiting than the walk's stack holds
};
struct OwnWalkStop {
    WalkBound bound = WalkBound::None;
    int limit = 0;
    int primitives = 0;
    int visited = 0;
    int largestChildren = 0;
};
int OwnPrimitiveComponents(void* actor, std::vector<void*>& out, OwnWalkStop& stop);

// SetNotifyRigidBodyCollision on the root; false keeps the collision but silences the
// OnComponentHit BP events (a mirror clump's landing handler would spawn a second pile).
bool SetActorRootNotifyRigidBodyCollision(void* actor, bool notify);

// The root's linear (cm/s) and angular (deg/s) velocity: the throw-energy transfer on release.
bool GetActorRootPhysicsVelocity(void* actor, FVector& outLin, FVector& outAng);

// The root's linear velocity (cm/s) alone, for a caller that reads it per row: `root` caches the root component,
// resolved from `actor` when it is not alive, so a row costs one dispatch and never the angular one. Game thread.
bool GetActorRootLinearVelocity(CachedObjRef& root, void* actor, FVector& outLin);

bool SetActorRootPhysicsVelocity(void* actor, const FVector& lin, const FVector& ang);

// Angular only, for a turning author: writing the linear component of a resting rig wakes it and it
// sinks.
bool SetActorRootPhysicsAngularVelocity(void* actor, const FVector& ang);

// The root's mass in kg (GetMass); 0 on failure. The native throw speed scales as
// 15000/max(mass,10).
float GetActorRootMass(void* actor);

// The root surface's UPhysicalMaterial (GetMaterial(0), then GetPhysicalMaterial()), the input
// lib_C::physSound takes; equivalent to the trace's answer for the single-material clump and pile.
// Null on failure.
void* GetActorRootPhysicalMaterial(void* actor);

// True only when the root body is positively confirmed asleep or not simulating; false on any
// failure. The host stamps kAtRest from it.
bool IsActorRootBodyAtRest(void* actor);

// The same question with the failure told apart: 1 when the root rigid body is awake, 0 when no body is, -1 when it could not be
// read (a root that is not a primitive, an unresolved function or a call that did not run). Game thread.
int ReadActorRootBodyAwake(void* actor);

// True when the actor's root is a live primitive component that simulates physics (the root through
// K2_GetRootComponent, then IsSimulatingPhysics); false for no root or a call that did not run.
bool IsActorRootSimulatingPhysics(void* actor);

}  // namespace ue_wrap::engine
