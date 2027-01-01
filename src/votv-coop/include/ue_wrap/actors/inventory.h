// ue_wrap/actors/inventory.h -- read/write the player-scoped inventory off the live UsaveSlot_C.
//
// Engine-wrapper layer: it owns the saveSlot reflection and the Fstruct_save /
// Fstruct_equipment struct walk. The field offsets and the TArray element strides are named
// constants in the .cpp, which is also where the stride's one trap is explained -- the stride
// is the 16-ALIGNED struct size, not the dump's raw `Size:` line. No network logic here:
// coop/items/inventory_wire serializes the POD below, and the host persistence and transport live
// in coop/items/player_inventory_sync.
//
// An inventory item is DATA, not an actor -- an Fstruct_save record (class, transform, key,
// typed key/value groups) -- so reading one means walking the nested TArrays. The value-group
// arrays are TArray<Fstruct_mX> where each Fstruct_mX wraps a single TArray<X>, giving a
// vector of vectors, except `signals`, which is a TArray<Fstruct_signalDataDynamic> directly.
// FNames and UClasses are read as STRINGS: as pointers they do not carry across peers, so the
// apply re-interns them.

#pragma once

#include "ue_wrap/actors/save_record.h"  // SaveRecord + its engine codec (the shared Fstruct_save home)

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::inventory {

// One Fstruct_equipment record (a propDynamic id + an embedded Fstruct_save + a tag).
struct EquipRecord {
    std::wstring propName;  // Fstruct_propDynamic.name FName
    std::wstring propKey;   // Fstruct_propDynamic.key FName
    ue_wrap::save_record::SaveRecord data;  // embedded Fstruct_save (occupies a 0x100 slot)
    std::wstring tag;       // FName
};

// The full player-scoped inventory snapshot.
struct PlayerInventory {
    std::vector<ue_wrap::save_record::SaveRecord> inventory;  // carried: saveSlot.GObjStack[0]
    std::vector<EquipRecord> equipment;  // saveSlot.equipment (worn)
    std::vector<EquipRecord> hold;       // saveSlot.hold (hands)
};

// Resolve the live UsaveSlot_C (via mainGamemode_C.saveSlot). Cached + IsLive-revalidated;
// re-walks on a level transition. null if not yet resolvable. Game thread.
void* ResolveSaveSlot();

// Read what the local player carries, wears and holds into `out` (cleared first): the live
// personal store below, plus saveSlot.equipment and saveSlot.hold, all three of which gameplay
// reads and writes in place. False before the world is up (no player container yet). Pure field
// reads plus FName::ToString, no UFunction dispatch. Game thread.
//
// saveSlot.inventoryData is deliberately not read: it is a projection mainGamemode::saveObjects
// writes and only the save-slot menu's repair routine reads, and on a client it never refreshes.
bool ReadAll(PlayerInventory& out);

// ---- THE LIVE PERSONAL STORE (read-only) ------------------------------------------------------
//
// What the player is ACTUALLY carrying right now, as the game maintains it during play:
//   mainGamemode.playerContainer -> .propInventory -> saveSlot.GObjStack[.Index]
//
// The player's inventory IS a container (Aprop_inventoryContainer_player_C derives from
// Aprop_container_C), so its contents live in the ONE global saveSlot.GObjStack addressed by
// propInventory.Index, exactly like a world container's. That slot is BAKED AT CONSTRUCTION
// rather than restored: the class's component template serializes index=0, player=true,
// customVolume=50000, so GObjStack[0] IS the player's inventory -- which is why the class's
// loadData override is an empty stub. Both live write paths land here: the world pickup
// (mainPlayer::putObjectInventory2 -> playerContainer.propInventory.addObject) and the
// container slot press (getObject -> addObject).
struct LivePersonalStore {
    int32_t slotIndex = -1;  // propInventory.Index -- measured to be 0 by construction
    std::vector<ue_wrap::save_record::SaveRecord> records;  // the live contents
};

// Read the live personal store into `out` (cleared first). False, with `out` left empty, if
// the gamemode, playerContainer, component or GObjStack slot is unresolvable, the index is
// out of range, or the component is not flagged personal. Pure field reads, no UFunction
// dispatch. Game thread.
//
// `Player == true` is the ADDRESS ASSERTION here, and the same flag is a REFUSAL in
// coop/props/container_contents_sync -- deliberately, from opposite sides of one boundary:
// that lane must never author a personal store, and this reader must never read anything
// else. ReadAll is the lane's reader and goes through this; coop/dev/live_store_readout prints
// the same records by content. The only writer is ApplyToSaveObject below, which the lane calls
// on a save object whose world does not exist yet.
bool ReadLivePersonalStore(LivePersonalStore& out);

// How many records the live personal store holds RIGHT NOW, without decoding any of them: the
// slot's TArray count alone. -1 when the save object or the slot is unresolvable.
//
// It exists because ReadLivePersonalStore interns every FName into a string, which is far too much
// to run from inside a Blueprint body -- and "how many records were in the store at the instant
// the game refreshed the quick-slot bar" is a question that can only be asked from in there. Pure
// field reads. Game thread.
int32_t LivePersonalStoreCount();

// The record of the live personal store whose key is `key`, copied into `out`, and its place among them into `at`
// when given. False when none holds it. Game thread.
bool ReadByKey(const std::wstring& key, ue_wrap::save_record::SaveRecord& out, size_t* at = nullptr);

// Takes the record whose key is `key` out of the live personal store by the container's own takeObj with no spawn, and has
// the container derive its names and volume again. False when no record holds it or the call did not run. Game thread.
bool TakeByKey(const std::wstring& key);

// WRITES BY KEY, to the live personal store (the same address assertions as the reader above): the record whose key is `key`
// gets one float or int written in place at floats[outer][first] or ints[outer][first]. A key the store does not hold is no
// error: false, nothing written. Game thread.
bool WriteFloatByKey(const std::wstring& key, size_t outer, size_t first, float value);
bool WriteIntByKey(const std::wstring& key, size_t outer, size_t first, int32_t value);

// The WRITE side, the apply on join: overwrite the player's GObjStack slot, equipment and hold on `saveSlot` with `inv`,
// as engine-OWNED TArrays built through reflection::EngineAlloc. The caller writes the REGISTERED save object BEFORE the
// native loadObjects() materializes it, the state a single-player load starts from: BeginPlay's recalculateNames()
// rebuilds the names from the slot's records, and volume and mass follow. equipment and hold are fixed-shape slot arrays
// the game never grows, so they keep the save object's slot count. A record with carried contents first gets a slot of
// `saveSlot`'s own GObjStack (container_inventory::PlaceNested) and is written naming it. The PREVIOUS buffers are
// orphaned on purpose, a few kilobytes once per join: freeing the nested arrays and strings recursively is far more
// crash-prone, and ours are GMalloc-owned, so a later engine realloc or free is allocator-matched. False, nothing written,
// if `saveSlot` is null or dead, GMalloc is unresolved, or there is no player slot or `equipment_def` / `hold_def` to take
// the game's blank from, the one AddEquipment sees as free. `whole`, when given, is false when a container's contents
// could not be placed: the rest is written, and that container stands without them. Game thread.
bool ApplyToSaveObject(void* saveSlot, const PlayerInventory& inv, bool* whole = nullptr);

// For the equipment drill's red (equip_blank_zeroed), called by its caller after the apply: every empty equipment and
// hold slot of `saveSlot` rewritten as a blank C++ record, the zeroed transform the game never sees as free. False,
// having written nothing, when `saveSlot` is dead or GMalloc is unresolved. Game thread.
bool ZeroEmptyEquipment(void* saveSlot);

// Writes the live save slot's first hold slot, the hand, for a dev drill that takes an item into the
// hand: the item's name (list_props' row), and in its record the class the player's updateHold
// spawns as the hand item and the name that item takes as it loads ("None" and a null class empty
// the hand). False when the save slot or its hold slot cannot be reached, or `classLeaf` names no
// loaded class. `fuel`, when given, is written as the record's second float group, the slot a gas can's
// getData fills and its loadData reads back as its amount; null leaves the record's floats as they were.
// `key`, when given, is the record's key, which the spawned item's loadData keeps as its own (a drill gives its staged item one
// the host can name); null leaves the record's key as it was.
// Game thread.
bool WriteHeldItem(const std::wstring& name, const wchar_t* classLeaf, const float* fuel = nullptr, const wchar_t* key = nullptr);

// The hand's whole record, the live save slot's first hold slot, read and written back; a record with no name and no class
// writes the game's own blank. The game's hand follows at its next updateHold, which destroys the item held before, and that
// item's end blanks the slot again: a caller that changes an item empties the hand first and writes the new record after. False
// when the slot cannot be reached. Game thread.
bool ReadHeldRecord(EquipRecord& out);
bool WriteHeldRecord(const EquipRecord& rec);

// The item name in the live save slot's first hold slot, the hand: the name the player's updateHold
// keys the game's item tables by (list_props, list_weapons). Empty when the hand holds nothing or the
// slot cannot be read. Game thread.
std::wstring ReadHeldItemName();

// The live save slot's first hold slot, the hand, whole: read into `out`, or written from `r` in place. A record read
// here, written back and followed by the player's updateHold is the same hand. The buffers a write replaces are orphaned,
// as ApplyToSaveObject's contract says, and a blank `r` is written as the game's own empty slot. False when the save slot
// or its hold slot cannot be reached, and for a write when the save object has no `hold_def`. Game thread.
bool ReadHold(EquipRecord& out);
bool WriteHold(const EquipRecord& r);

// Every item in the hand and the live personal store whose prop row is one of the `count` `names`, the hand's first: which name,
// its key, and the float its own class keeps (floats[1][0]: a battery's energy, a tank's fuel), when its record has one. Names are
// compared as numbers and nothing else of a record is read, so it may run several times a second. Empty before the world is up.
// Game thread.
struct NamedItem {
    size_t       name = 0;
    bool         held = false;
    bool         hasCharge = false;
    float        charge = 0.f;
    std::wstring key;
};
std::vector<NamedItem> ItemsNamed(const reflection::FName* names, size_t count);

// One float of the hand's record, written in place at floats[outer][first]. The actor in the hand keeps its own. Game thread.
bool WriteHeldFloat(size_t outer, size_t first, float value);

// The personal store's record of `key` written over whole, its place kept. False when no record has it. Game thread.
bool ReplaceByKey(const std::wstring& key, const ue_wrap::save_record::SaveRecord& rec);

// The personal store's item of `key` taken out and gone, through the game's own takeObj (the names, the volume and the mass
// follow). False, nothing taken, when no record has it or the game refused. Game thread.
bool TakeOutByKey(const std::wstring& key);

// One record into the personal store at place `at`, or last when there are fewer, whatever room is left: it gives back what
// TakeOutByKey took. False, nothing written, before the world is up. Game thread.
bool PutIn(const ue_wrap::save_record::SaveRecord& rec, size_t at);

}  // namespace ue_wrap::inventory
