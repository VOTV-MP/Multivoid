// ue_wrap/actors/nail.h -- engine access for nail_C and the classes below it (nail_ax, nail_ax_super, nail_ball,
// nail_long, nail_super, nail_pin): the nail's two ends, the keys it resolves them from, its constraint and its
// attachment. A nail is an Aactor_save_C whose Blueprint holds two actors, actor_A and actor_B, a
// PhysicsConstraintComponent that joins their root bodies, and an attachment to one of them; the balloon (prop_balloon_C)
// holds a PhysicsConstraint of its own that ties it to a nail's A root. Engine-wrapper layer (principle 7): reflected
// reads and calls, with no gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/actors/nail.cpp.

#pragma once

#include "ue_wrap/core/types.h"  // FVector, FRotator

namespace ue_wrap::nail {

// Every live nail of the current world (nail_C and every class below it, never a class default object), one call each, by
// the object index's lists of the classes that have instances. False, and nothing called, when the index cannot answer now (not seeded, or behind the
// engine's births), when there is no world, or off the game thread: the caller decides what to do then. `fn` creates and
// destroys nothing.
using NailFn = void (*)(void* ctx, void* nail);
bool ForEachLiveNail(NailFn fn, void* ctx);

// Whether `cls` is nail_C or a class below it, by the class chain. False for null, and while nail_C is not loaded.
bool IsNailClass(void* cls);

// The nail's own processKeys: the game resolves actor_A_key and actor_B_key to the two ends through its key map and
// starts the nail's frameDelay, aea and assign. False for a dead nail, an unresolved function or a call that did not run.
bool ProcessKeys(void* nail);

// UPhysicsConstraintComponent::BreakConstraint on the component `actor` holds in its field `componentField` (a nail's and
// a balloon's are both "PhysicsConstraint"): the joint is terminated and the attachment and the nail's flags stay. False
// when the actor is dead, holds no such component, or the call did not run.
bool BreakConstraintOf(void* actor, const wchar_t* componentField);

// The nail's actor_A and actor_B, each null when unset or not a live object. False when `nail` is dead or its class has
// neither field.
bool EndActors(void* nail, void*& a, void*& b);

// `actor`'s root attached to `parent`'s through K2_AttachToActor (KeepWorld, welded, as the nail's own bodies attach),
// then the root's relative location and rotation set to the given values, so the actor follows `parent` from that pose.
// False for a dead actor or parent, or a call that did not run.
bool AttachToWithRelative(void* actor, void* parent, const FVector& loc, const FRotator& rot);

// The nail root's RelativeLocation and RelativeRotation, read from memory: the pose relative to what it is attached to
// (its own world pose when it is attached to nothing). False when the root does not resolve.
bool ReadRelativeTransform(void* nail, FVector& loc, FRotator& rot);

}  // namespace ue_wrap::nail
