// ue_wrap/world/dirthole_hole.h -- standalone engine access for VOTV's holes: Adirthole_C (the shovel's dig, a zombie's, a funguy's and a
// goreSlither's landing) and its subclass dirthole_rake_C (the rake's dig). Principle-7 engine-wrapper layer: reflection reads and writes
// of a hole's fields, its spawn, and the ground trace a dig's own branch makes; no network logic and no coop state (coop::bury_* own them).
//
// A hole is an actor, not saved, whose life is `InitialLifeSpan` 300. Its BeginPlay IS its reveal (loot by the mound it overlaps), so a
// hole made as a copy is one whose BeginPlay the lane cancels. `matType` picks its material at construction: 0 dirt or grass, 1 gravel,
// 2 sand.

#pragma once

namespace ue_wrap::dirthole_hole {

// The classes a hole row names, by index (coop::net::kBuryHoleClassCount of them): 0 dirthole_C, 1 dirthole_rake_C.
inline constexpr int kClassCount = 2;

// The class name of an index, or null past kClassCount.
const wchar_t* ClassName(int index);

// The index of `actor`'s class, matched by the class's own name; -1 for null, or for a class that is not one of the two (a subclass of
// dirthole_C the lane has no index for included). No allocation. Game thread.
int ClassIndexOf(void* actor);

}  // namespace ue_wrap::dirthole_hole
