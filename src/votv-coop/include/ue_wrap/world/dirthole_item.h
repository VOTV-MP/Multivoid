// ue_wrap/world/dirthole_item.h -- standalone engine access for VOTV's buried-item mounds: Adirthole_item_C and its two
// subclasses, dirthole_item_3am_C and dirthole_item_goreSlither_C. Principle-7 engine-wrapper layer: reflection reads and
// writes of a mound's fields and the calls of its own functions, no network logic and no coop state (coop::bury_* own them).
//
// A mound is a saved actor (actor_save_C): the item the spawner picked is its `name`, `time` the seconds it lives unobserved
// and `s` its age. A mound a player buried has `grab` set and holds the prop in `ac`; `showItem` keeps that prop visible.
// Every mound of the world is in the gamemode's `allDirtholeItems`, its BeginPlay's own Add.

#pragma once

#include <cstdint>

namespace ue_wrap::dirthole_item {

// The classes a mound row names, by index (coop::net::kBuryClassCount of them): 0 dirthole_item_C, 1 dirthole_item_3am_C,
// 2 dirthole_item_goreSlither_C.
inline constexpr int kClassCount = 3;

// The class name of an index, or null past kClassCount.
const wchar_t* ClassName(int index);

// The index of `actor`'s class, matched by the class's own name (a subclass of a mound class that is not one of the three is
// -1), with no allocation. -1 for null or a class that is not a mound's. Game thread.
int ClassIndexOf(void* actor);

}  // namespace ue_wrap::dirthole_item
