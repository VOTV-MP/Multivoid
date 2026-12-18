// ue_wrap/devices/floppy_slot.h -- the floppy slot: the fields a VOTV device holds a disc in,
// for every device class that has one.
//
// Alaptop_C and AserverBox_C carry the same four: floppyType (negative when empty, and the index
// lib_C::floppyFromType reads a class and a mesh out of), floppyReadwrites, floppyData, and
// floppyObjectData, the JSON of the disc's save struct that the insert captures and the eject
// spawns the disc back from. The laptop adds the two its second hitbox needs. AkerfurOmega_C has
// three of the four and rebuilds a disc by property name instead; it is not a row here, because
// the robot has no lane and a slot row would have no identity to travel under.
//
// Applying a slot is more than the fields: the laptop's widget refreshes through updFloppy, and
// the box, whose mesh swap is inline in two EX_LocalVirtualFunction verbs, gets its mesh set
// here. The mesh's pose needs no help -- the eject parks it at the in-slot transform first.
//
// No network logic, no coop state (principle 7). Game thread only.

#pragma once

#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::floppy_slot {

// A device class that holds a disc in the slot above. The value is on the wire, so a row is
// appended, never renumbered.
enum class DeviceKind : uint8_t {
    Laptop    = 0,
    ServerBox = 1,
};
inline constexpr uint8_t kDeviceKindCount = 2;

// lib_C::floppyFromType indexes a list of exactly this many disc classes, and indexes it
// unconditionally: a type outside it makes the box's own eject spawn from a null class. Any
// negative value means "empty" everywhere the game reads the field.
inline constexpr int32_t kSlotTypeCount = 7;
inline constexpr bool IsSlotType(int32_t t) { return t < 0 || t < kSlotTypeCount; }

struct Scalars {
    int32_t floppyType = -1;   // negative = empty
    int32_t readWrites = -1;   // the inserted disc's remaining writes
    bool    zip        = false;  // laptop only; the box refuses a zip disc before it ever inserts
};

struct Content {
    std::wstring              nametype;    // laptop only (floppyNametype)
    std::wstring              objectData;  // the disc's save struct as JSON
    std::vector<std::wstring> data;        // the disc's data rows
};

// One kind's class and members, resolved by class_ready when the class loads (and again when it loads again); true once
// every member this kind declares is in hand. Resolution is per kind, so a device the world has
// not placed cannot cost the other one its slot.
bool EnsureResolved(DeviceKind kind);

bool ReadScalars(DeviceKind kind, void* device, Scalars& out);
bool ReadContent(DeviceKind kind, void* device, Content& out);

// Alloc-free digest over the slot's raw field buffers -- the scalars, and the FString and
// TArray<FString> bytes read through their headers, with no string minted. It is the poll's
// pre-filter, so a full read runs only where the digest moved. `Occupancy` hashes which disc sits
// in the slot (its type, zip, name type and record) and leaves out what a disc's own files change
// while it sits there (the rows, the read-writes): a device whose file edits another lane carries.
enum class DigestScope : uint8_t { Whole, Occupancy };
bool ReadDigest(DeviceKind kind, void* device, uint64_t& out, DigestScope scope);

// The slot's OVERLAP entries: the BeginOverlap delegates a device binds on the hitbox that feeds
// its slot, which take a disc without anybody pressing anything. The box binds one on `Box`, the
// laptop two -- `floppyHitbox` and `zipHitbox`. They are delegate broadcasts, so ProcessEvent
// dispatches them and a caller may intercept one; the insert verb they end in is
// EX_LocalVirtualFunction and cannot be reached at all.
//
// Resolved once the kind's class is ready (a missing slot field leaves it unready and the entries unnamed), the delegate
// names paced by their own backoff, and dropped with the class when it is unlisted.
inline constexpr size_t kMaxSlotOverlapEntries = 2;
size_t SlotOverlapEntries(DeviceKind kind, facts::Resolved out[], size_t cap);

// The one holder of what the entries gave (interceptors on their UFunctions) is told, on the game thread, each time a kind's
// class is unlisted and its entries are dropped, so it hands them back and asks again once the class is ready. Null clears.
using OverlapGoneFn = void (*)();
void SetOverlapGoneFn(OverlapGoneFn fn);

// How many entries this kind DECLARES, which is a fact about the class and needs no resolve. It
// separates the two answers `SlotOverlapEntries` folds into zero: a kind that has no entry to give,
// and one whose class has not loaded yet.
size_t SlotOverlapEntryCount(DeviceKind kind);

// Receiver-side apply: the scalars raw (the game writes them raw too), the strings through an
// engine-side mint, then the kind's own refresh.
bool WriteSlot(DeviceKind kind, void* device, const Scalars& st, const Content& content);

// The empty slot: floppyType to -1 and the rows cleared -- what the device's own eject writes,
// and no more. Its deferred spawn reads floppyReadwrites and floppyObjectData a second later.
bool ClearSlot(DeviceKind kind, void* device);

// The save key an objectData JSON carries: the identity the device's own eject hands its disc
// back under (prop_C::loadData takes the key from it). Empty when the JSON has no key member,
// which is what a blank or a cut JSON reads, and the eject then keeps the key it minted.
std::wstring ObjectDataKey(const std::wstring& json);

}  // namespace ue_wrap::floppy_slot
