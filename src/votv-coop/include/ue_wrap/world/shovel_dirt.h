// ue_wrap/world/shovel_dirt.h -- standalone engine access for the dirt a shovel carries and throws. A dig loads the player's shovel
// component (mainPlayer_C::wSubmesh) with the dirtball mesh (mainPlayer.cpp:2430); a later swing's notify calls throwShovelItem, which
// spawns a prop_dirtball_C at that component's world transform, sets its static mesh's linear velocity, and leaves the component to be
// cleared by the caller (:17024-17048, :2385). Principle-7 engine-wrapper layer: reads and one spawn, no network logic and no coop state
// (coop::bury_throw_* own them). Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::shovel_dirt {

// What `player`'s (a mainPlayer_C) shovel component shows. Empty: it holds no dirtball mesh. Loaded: it does, and `place` and `rot` are
// the component's world location and rotation (the transform throwShovelItem spawns the ball at). Unread: the component, its mesh or its
// transform did not read, so what it holds is not known.
enum class State : uint8_t { Empty, Loaded, Unread };
struct Load {
    FVector place{};
    FRotator rot{};
};
State Read(void* player, Load& out);

// A prop_dirtball_C begun at (`place`, `rot`), finished, and its static mesh's linear velocity set to `vel` (the replacing form, as the
// game's SetPhysicsLinearVelocity with bAddToCurrent false): the three steps of throwShovelItem. NoClass: the class is not loaded here.
// NoSpawn: the begin or the finish gave no actor. NoMesh: the ball stands but its mesh did not take the velocity. `ball` is the actor
// for Ok and NoMesh, else null.
enum class Spawn : uint8_t { Ok, NoClass, NoSpawn, NoMesh };
Spawn SpawnDirtball(const FVector& place, const FRotator& rot, const FVector& vel, void*& ball);

}  // namespace ue_wrap::shovel_dirt
