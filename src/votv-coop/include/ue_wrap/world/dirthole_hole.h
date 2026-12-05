// ue_wrap/world/dirthole_hole.h -- standalone engine access for VOTV's holes: Adirthole_C (the shovel's dig, a zombie's, a funguy's and a
// goreSlither's landing) and its subclass dirthole_rake_C (the rake's dig). Principle-7 engine-wrapper layer: reflection reads and writes
// of a hole's fields, its spawn, and the ground trace a dig's own branch makes; no network logic and no coop state (coop::bury_* own them).
//
// A hole is an actor, not saved, whose life is `InitialLifeSpan` 300. Its BeginPlay IS its reveal (loot by the mound it overlaps), so a
// hole made as a copy is one whose BeginPlay the lane cancels. `matType` picks its material at construction: 0 dirt or grass, 1 gravel,
// 2 sand.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <vector>

namespace ue_wrap::dirthole_hole {

// The classes a hole row names, by index (coop::net::kBuryHoleClassCount of them): 0 dirthole_C, 1 dirthole_rake_C.
inline constexpr int kClassCount = 2;

// The class name of an index, or null past kClassCount.
const wchar_t* ClassName(int index);

// The index of `actor`'s class, matched by the class's own name; -1 for null, or for a class that is not one of the two (a subclass of
// dirthole_C the lane has no index for included). No allocation. Game thread.
int ClassIndexOf(void* actor);

// A hole as the actor stands: its class, where it stands, its rotation, its scale (the dig makes 1 by 1 by 1, a funguy's is uniform
// 0.5 to 1.5, a zombie's is 2 by 2 by 1) and its matType.
struct Hole {
    int cls = 0;
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    ue_wrap::FVector scale{1.f, 1.f, 1.f};
    int matType = 0;
};

// The hole as it stands now. False for a null or dead actor, a class that is not one of the two, or a place or rotation that does not
// read (`out` is then unspecified); a matType that does not read is 0. Game thread.
bool Read(void* hole, Hole& out);

// A hole of `h`'s class made as the game's dig makes one: spawned deferred at its place, rotation and scale, its
// `matType` written before its BeginPlay runs. Null when the class does not resolve or the spawn fails. Game thread.
void* Spawn(const Hole& h);

// Every live hole of the two classes the world holds now, appended to `out` (exactly those classes, their class default objects left
// out: a subclass with no index is not listed). A class that is not loaded holds none and is not loaded here. Game thread.
void LiveHoles(std::vector<void*>& out);

// A class whose path load failed is not loaded again by Spawn until this: the caller says so when its world changes. Game thread.
void ForgetFailedLoads();

// What the dig's own branch finds at a place (mainPlayer.cpp's dig notify, prop_rake.cpp's use): the ground the dig takes is a hit of a
// static object that does not simulate physics, whose physical material is sand, dirt, gravel or grass. `Unreadable` when the trace
// did not run (no world, the trace's layout does not resolve); `Refused` for a hit that is not such ground, or no hit.
enum class Ground : uint8_t { Unreadable, Refused, Takes };
struct GroundRead {
    Ground verdict = Ground::Unreadable;
    int matType = 0;               // the game's own pick: sand 2, gravel 1, else 0 (only when it Takes)
    ue_wrap::FVector point{};      // where the trace met the ground (only when it Takes)
    ue_wrap::FVector normal{0.f, 0.f, 1.f};   // the ground's normal at that point (only when it Takes)
};

// The rotation the game's dig gives the hole it makes (mainPlayer.cpp's dig notify, prop_rake.cpp's use): the engine's
// MakeRotationFromAxes(cross(forward, normal), forward, normal), where `forward` is the digger's forward vector and `normal` the
// ground's, called through the engine (UKismetMathLibrary on its class default object), so the result is the engine's own for any input,
// a zero or parallel pair included. False when the library, the function or the call does not resolve (`out` is then unspecified).
// Game thread.
bool DigRotation(const ue_wrap::FVector& forward, const ue_wrap::FVector& normal, ue_wrap::FRotator& out);

// The dig's ground at `place`: a line of 100 cm either way of it over the static objects. Game thread.
GroundRead GroundAt(const ue_wrap::FVector& place);

}  // namespace ue_wrap::dirthole_hole
