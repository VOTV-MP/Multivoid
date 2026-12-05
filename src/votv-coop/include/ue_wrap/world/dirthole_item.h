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
//
// `name` is the item's name when it is printable ASCII of at most 255 characters (`nameAscii`), else empty; `nameHash` is the
// FNV-1a 64 hash of the name as UTF-8 (HashName), 0 when the name did not read. `unread` has a bit for each field that did not
// read (it keeps its default).
struct Mound {
    int cls = 0;
    ue_wrap::FVector at{};
    float yaw = 0.f;
    std::string name;
    uint64_t nameHash = 0;
    bool nameAscii = false;
    float time = 0.f;
    float s = 0.f;
    bool grab = false;
    bool showItem = false;
    uint8_t unread = 0;
};
inline constexpr uint8_t kUnreadYaw = 0x01, kUnreadName = 0x02, kUnreadTime = 0x04, kUnreadS = 0x08, kUnreadGrab = 0x10,
                         kUnreadShowItem = 0x20;

// How much of a mound read: Gone (not live, or not a mound of the three classes), Unplaced (its class reads, its location does not),
// Partial (class and place read, `unread` names the rest), Whole.
enum class ReadState : uint8_t { Gone, Unplaced, Partial, Whole };
ReadState ReadPartial(void* mound, Mound& out);

// ReadPartial that is Whole and whose name is printable ASCII: every field, as the drill compares them. `out` is unspecified when
// false. Game thread.
bool Read(void* mound, Mound& out);

// FNV-1a 64 over `name` encoded as UTF-8. Any thread.
uint64_t HashName(const std::wstring& name);

// The item names the level's spawners draw a mound's name from, with their hashes; those that are printable ASCII: the `loot` map's
// keys of every live undergroundGarbageSpawner_C, and the `items` keys of every area in the gamemode's `allBuriedItemAreas` (the
// table prepareItems builds a roll from, whatever place the last roll was at). Game thread.
//
// True only for the whole table. False, with `*why` (when given) naming the first reason, when it is not: a map whose head or key
// lies outside what a map of this layout holds leaves `out` empty and no name is rendered from it; a table with no area (the
// gamemode holds none yet, or one is not live) keeps the spawner's names in `out`, as a partial table the caller reads again.
struct ItemName {
    uint64_t hash;
    std::string name;
};
bool ReadItemNames(std::vector<ItemName>& out, const char** why = nullptr);

// The prop a grab mound holds (`ac`), or null when none or not live. Game thread.
void* AcOf(void* mound);

// The gamemode's `allDirtholeItems`, every live entry in order. False when the gamemode or the array does not read (`out` is
// then untouched). Game thread.
bool ReadHeld(std::vector<void*>& out);

// A mound of `m`'s class made as the game makes one: spawned deferred at its place and yaw, its `name`, `time`, `s`, `grab` and
// `showItem` written before its BeginPlay runs. Null when the class does not resolve or the spawn fails. Game thread.
void* Spawn(const Mound& m);

// A class whose path load failed is not loaded again by Spawn until this: the caller says so when its world changes. Game thread.
void ForgetFailedLoads();

// The game's own functions on a mound: buryItem(prop) (hides `prop` and sets `ac`; the game guards nothing, so the caller calls it
// once per mound) and pullOut() (shows `ac` again). And digUp() on a prop. False when the function does not resolve or
// dispatch. Game thread.
bool BuryItem(void* mound, void* prop);
bool PullOut(void* mound);
bool DigUp(void* prop);

}  // namespace ue_wrap::dirthole_item
