// ue_wrap/actors/container_inventory.h -- a world container (prop_container_C) and the propInventory_C
// component that holds its contents: the reflected fields that tie the two together, the slot of the
// save slot's shared GObjStack the contents live in, and the game's own verbs that re-derive what the
// container shows from them. Engine-wrapper layer (principle 7): no wire and no arbitration, which
// coop/props/container_contents_sync owns. Every reflected offset is resolved once and cached; -1 means
// looked and failed, never retried, never guessed. Game thread.
#pragma once

#include "ue_wrap/actors/save_record.h"

#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace ue_wrap::container_inventory {

// Whether `actor` is a container, and `obj` a propInventory component. A class not loaded yet, or
// still loading, answers false and is asked for again at the next call.
bool IsContainer(void* actor);
bool IsInventory(void* obj);

// The propInventory component of a container actor, live, or null.
void* InventoryOf(void* container);
// The container that owns a propInventory component, live, or null.
void* OwnerOf(void* inventory);

// Fail closed: true only for a WORLD container's own inventory. Player true is a personal inventory
// (mainPlayer and ui_playerInventory share the same global GObjStack, and GObjStack[0] is the local
// player's inventory by construction, baked by the player container's component template); an
// unresolvable flag reads as personal too. ue_wrap::inventory::ReadLivePersonalStore asserts the same
// flag in the other direction.
bool IsWorldInventory(void* inventory);

// The live TArray<Fstruct_save> holding this inventory's contents inside saveSlot.GObjStack (the
// struct_mObject element's single field, at +0), or null when the save slot, the offsets or the index
// do not resolve. An index of -1 is a component never initialised, with nothing to read or write.
uint8_t* ContentsSlot(void* inventory);

// The records the slot holds, read whole. False when the slot does not resolve, or when it holds more
// than `maxRecords` (nothing is read then: a cut read is a silent lie); `countOut`, when given, is the
// slot's record count, or -1 when it does not resolve.
bool ReadContents(void* inventory, std::vector<save_record::SaveRecord>& out, size_t maxRecords,
                  int32_t* countOut = nullptr);

// The record count of GObjStack[stackIndex], the contents of the container whose Index that is. False when the save
// slot, the field or the index (negative, or past the array) does not resolve; `count` is then 0.
bool ReadStackCount(int32_t stackIndex, int32_t& count);

// The records of GObjStack[stackIndex], whether or not a container is bound to it, and the array's length (-1 when the
// save slot or the field does not resolve). False when the index is negative or past the array, or the slot holds more than
// `maxRecords`; `out` is then left as it was.
bool ReadStack(int32_t stackIndex, std::vector<save_record::SaveRecord>& out, size_t maxRecords, int32_t& arrayLength);

// The GObjStack index an inventory component is bound to (its Index; -1 is one never initialised). False when the field
// does not resolve.
bool StackIndexOf(void* inventory, int32_t& index);

// The GObjStack index a container record carries (ints[0][0]; an empty array reads as 0, as the game reads it).
// False when the record is not a container's.
bool ContainerStackIndex(const save_record::SaveRecord& r, int32_t& index);

// What a put into `container` is judged on, as propInventory.addObject reads it: the volume room, whether the
// inventory is infinite, whether the container is a mailbox, whether it is locked (playerUsedOn returns early on it).
struct PutTerms {
    float maxVol;
    float currVol;
    bool infinite;
    bool ownerIsMailbox;
    bool locked;
};
// False when `container` has no live inventory or a field does not resolve; `out` is then zeroed.
bool ReadPutTerms(void* container, PutTerms& out);

// Whether the inventory's filter holds the class `cls` (an exact class, as addObject asks it). False when the filter
// does not read; `holds` is then false.
bool FilterHolds(void* inventory, void* cls, bool& holds);

// Whether a record's class is a container. A container record's ints[0][0] is its own GObjStack index,
// which prop_container::loadData reads unguarded and propInventory::init binds when it is >= 0; -1 is
// the class default's "none", the value the init guard is written against.
bool IsContainerRecord(const save_record::SaveRecord& r);
// IsContainerRecord, after the record's class is loaded when this process has not loaded it: only a Blueprint of the
// container family under the game's objects loads (class_resolve::Family). For a record out of a stored file, whose
// class may be one the hosted world has not touched. Game thread.
bool ResolveContainerRecord(const save_record::SaveRecord& r);
bool CarriesInventoryIndex(const save_record::SaveRecord& r);
// Set ints[0][0] to -1, keeping every other entry. Never by clearing ints: an empty array reads as
// index 0, which the guard passes, and the container would bind GObjStack[0].
void ClearInventoryIndex(save_record::SaveRecord& r);

// A container record's contents where its index cannot travel. AttachNested reads the contents of `r`'s own GObjStack
// slot into r.nested (each nested container's own too, kMaxNestDepth levels deep), marks them carried and clears the
// index: what a send site ships in the index's place. An empty slot is carried with no records. Not carried, the index
// only cleared: a record that names no slot (a bag never set up, whose init and loot are still to come), one of the
// players' own slots, a slot past the array, more than 512 records, records in a container kMaxNestDepth deep. The last
// two are what the return names, anywhere in the tree: a sender that must lose nothing does not send.
//
// PlaceNested writes carried contents into a slot of `saveSlot`'s GObjStack and sets `r`'s index to it: the slot given
// to the same container key before while it stands, else a new one appended, as the container's own Init appends one.
// `given`, when passed, collects one apply's slots, so a second container of one key in it takes its own. Appending moves
// every slot, so a caller takes any slot pointer after the write. False when nothing is carried, the save object or its
// array do not resolve, or a container inside was not placed. `r` is consumed: its nested records move into the slot, so
// a caller writes a copy it does not need again. `load` is the load mode of its writes (ClassLoad, save_record.h). The
// join's apply places a profile's carried contents this way (inventory::ApplyToSaveObject). Game thread.
inline constexpr int kMaxNestDepth = 3;
inline constexpr int32_t kPersonalSlots = 3;   // GObjStack[0..2] are the players' own; no container's contents live there
enum class NestRead { Whole, TooMany, TooDeep };
NestRead AttachNested(save_record::SaveRecord& r);
bool PlaceNested(void* saveSlot, save_record::SaveRecord& r, save_record::ClassLoad load,
                 std::unordered_set<int32_t>* given = nullptr);

// Re-derive what the container shows -- currVol, Mass, the display names -- through the game's own
// verbs (updateVolumesAndMass on the container, recalculateNames on the inventory), never by raw
// writes. Either argument may be null. A verb that does not resolve is said once.
void RederiveShownState(void* container, void* inventory);

// The inventory's currVol. False when the field does not resolve.
bool CurrentVolume(void* inventory, float& out);

// The inventory's maxVol, the capacity addObject's volume check reads (a take fits while the item's volume plus
// currVol is at most maxVol). False when the field does not resolve.
bool MaxVolume(void* inventory, float& out);
// Dev: a raw write of maxVol, for the intent drill's full-pocket arm; the caller writes the old value back. False
// when the field does not resolve.
bool SetMaxVolume(void* inventory, float value);

// Empties what addLoot fills the inventory from (its lootTableEntry and randomLoot), so its init, which runs a tick after the
// container's spawn when it binds no slot yet, adds nothing. False when a field does not resolve. Game thread.
bool ClearLoot(void* inventory);

// Whether the container's inventory component has run its init: its `obj` field, set on init's first
// line and never cleared, is live. False when the component or the field does not resolve.
bool InventoryInitialized(void* container);

// Keeps a container that only stands for a look from taking a slot in the save. prop_container.spawned runs a frame after
// the begin play and calls the inventory's init only while its `obj` is not live, and that init appends a slot to GObjStack
// for an index below 0. This writes `obj` as the init's first line does. Call it in the call that finished the spawn. True
// for an actor that is no container; false when the component, its mesh or the field does not resolve. Game thread.
bool SkipInit(void* actor);

// The length of the container's `nameData`, one row per record: the list updateVolumesAndMass sums and the inventory
// screen names its rows from; recalculateNames rebuilds it from the records. False, `count` zero, when the field does
// not resolve.
bool ReadNameCount(void* container, int32_t& count);

// Whether the gamemode's allContainers field resolves, which AllContainers cannot say: it reads an
// empty registry and an unresolved field both as zero entries.
bool AllContainersResolved(void* gamemode);

// The gamemode's allContainers registry, null and non-live entries skipped: copies up to `cap` actor
// pointers into `out` and returns the count copied. Zero when the gamemode or the field does not resolve.
size_t AllContainers(void* gamemode, void** out, size_t cap);

}  // namespace ue_wrap::container_inventory
