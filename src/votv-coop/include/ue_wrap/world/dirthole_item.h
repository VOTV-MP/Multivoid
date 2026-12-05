// ue_wrap/world/dirthole_item.h -- standalone engine access for VOTV's buried-item mounds: Adirthole_item_C and its two
// subclasses, dirthole_item_3am_C and dirthole_item_goreSlither_C. Principle-7 engine-wrapper layer: reflection reads and
// writes of a mound's fields and the calls of its own functions, no network logic and no coop state (coop::bury_* own them).
//
// A mound is a saved actor (actor_save_C): the item the spawner picked is its `name`, `time` the seconds it lives unobserved
// and `s` its age. A mound a player buried has `grab` set and holds the prop in `ac`; `showItem` keeps that prop visible.
// Every mound of the world is in the gamemode's `allDirtholeItems`, its BeginPlay's own Add.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::dirthole_item {

// The classes a mound row names, by index (coop::net::kBuryClassCount of them): 0 dirthole_item_C, 1 dirthole_item_3am_C,
// 2 dirthole_item_goreSlither_C.
inline constexpr int kClassCount = 3;

// The class name of an index, or null past kClassCount.
const wchar_t* ClassName(int index);

// The index of `actor`'s class, or of a class, matched by the class's own name (a subclass of a mound class that is not one of
// the three is -1), with no allocation. -1 for null or a class that is not a mound's. Game thread.
int ClassIndexOf(void* actor);
int ClassIndexOfClass(void* cls);

// A mound as a row carries it: its class, where it stands and its yaw, the item's name (ASCII), its life and age, and whether a
// player buried a prop in it.
struct Mound {
    int cls = 0;
    ue_wrap::FVector at{};
    float yaw = 0.f;
    std::string name;
    float time = 0.f;
    float s = 0.f;
    bool grab = false;
    bool showItem = false;
};

// Reads a live mound's fields. False when it is not a mound of the three classes, or a field does not read, or its name is not
// ASCII; `out` is then unspecified. Game thread.
bool Read(void* mound, Mound& out);

// The prop a grab mound holds (`ac`), or null when none or not live. Game thread.
void* AcOf(void* mound);

// The gamemode's `allDirtholeItems`, every live entry in order. False when the gamemode or the array does not read (`out` is
// then untouched). Game thread.
bool ReadHeld(std::vector<void*>& out);

// A mound of `m`'s class made as the game makes one: spawned deferred at its place and yaw, its `name`, `time`, `s`, `grab` and
// `showItem` written before its BeginPlay runs. Null when the class does not resolve or the spawn fails. Game thread.
void* Spawn(const Mound& m);

// The game's own functions on a mound: buryItem(prop) (hides `prop` and sets `ac`; the game guards nothing, so the caller calls it
// once per mound) and pullOut() (shows `ac` again). And digUp() on a prop. False when the function does not resolve or
// dispatch. Game thread.
bool BuryItem(void* mound, void* prop);
bool PullOut(void* mound);
bool DigUp(void* prop);

}  // namespace ue_wrap::dirthole_item
