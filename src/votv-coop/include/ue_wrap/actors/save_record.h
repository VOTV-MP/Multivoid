// ue_wrap/actors/save_record.h -- the Fstruct_save record: its POD form, its engine codec,
// and the TArray primitives both are built on.
//
// Principle-7 engine-wrapper layer, and the one implementation of this codec: a container's
// contents are a TArray<Fstruct_save> in the global saveSlot.GObjStack, exactly what the player
// inventory is, so both lanes read it from here rather than each keeping a copy.
//
// The fact the whole file rests on: a saved item is DATA, not an actor -- a Fstruct_save
// record of class, transform, key and typed key/value groups. Reading one means walking the
// nested TArrays: each value group is a TArray<Fstruct_mX> whose element wraps a single
// TArray<X>, giving a vector of vectors, except `signals`, which is a TArray of
// Fstruct_signalDataDynamic directly. FNames and UClasses are read as STRINGS, since neither
// pointer is portable across peers; they are re-interned or resolved by name on apply.
//
// Game thread (the write side mints FStrings + interns FNames through the engine).

#pragma once

#include "ue_wrap/actors/prop.h"           // PropFamily, the default family of a record's own class
#include "ue_wrap/core/class_resolve.h"    // Load
#include "ue_wrap/desk/signal_dynamic.h"  // Row -- the 0x70 signal sub-element (reused, not reinvented)

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::save_record {

// How a class leaf name on a record resolves to a UClass as the record is written: through
// class_resolve::ResolveClass under a `Load`. A peer applying data IT RECEIVED FROM AN ATTACKER (the host
// taking a client's record) passes Load::LookupOnly: the object index alone, so an attacker's unknown name
// costs a hash probe, never a load. A client applying the host's own record (and every local write) passes
// Load::Immediate: a class it has not loaded loads from its asset, since the record cannot wait.
using ClassLoad = ue_wrap::class_resolve::Load;

// One Fstruct_save record as engine-agnostic POD (the wire layer serializes this).
struct SaveRecord {
    std::wstring className;          // TSubclassOf<AActor> leaf name; empty = null class
    std::array<float, 10> xform{};   // FTransform: quat(x,y,z,w) + loc(x,y,z) + scale(x,y,z)
    std::wstring key;                // FName
    // Value groups: TArray<Fstruct_mX> (each Fstruct_mX = TArray<X>) -> vector<vector<X>>.
    std::vector<std::vector<uint8_t>>               bools;
    std::vector<std::vector<float>>                 floats;
    std::vector<std::vector<int32_t>>               ints;
    std::vector<std::vector<std::wstring>>          strings;
    std::vector<ue_wrap::signal_dynamic::Row>       signals;  // TArray<signal> directly (flat)
    std::vector<std::vector<std::wstring>>          classes;  // TSubclassOf leaf names
    std::vector<std::vector<std::array<float, 3>>>  vectors;  // FVector
    std::vector<std::vector<std::array<float, 3>>>  rotators; // FRotator (pitch,yaw,roll)
    std::vector<std::vector<std::array<float, 10>>> transforms; // FTransform packed
    std::vector<std::vector<uint8_t>>               bytes;
    std::vector<std::vector<std::wstring>>          names;    // FName
    // A container record's contents, carried with it where its GObjStack index cannot travel (the index names a slot of
    // the sender's array): container_inventory::AttachNested fills them at a send site and clears the index, a wire
    // codec fills them where it parses, and WriteSaveRecord gives them a slot of this machine's array
    // (container_inventory::PlaceNested). Unset elsewhere.
    std::vector<SaveRecord>                         nested;
    bool                                            nestedCarried = false;
};

// The record's ten typed groups, in the order SaveRecord declares them (`signals` is flat and has no address).
enum class RecordGroup : uint8_t { Bools, Floats, Ints, Strings, Classes, Vectors, Rotators, Transforms, Bytes, Names };

// One field of a record is addressed by position, since the record carries no names: `count` elements from
// [group][outer][first], where `outer` is the leaf class level that wrote them (Aprop_C's own is 0, a subclass appends
// the next). Every reader of a record's fields names one this way.
struct RecordField {
    RecordGroup group;
    uint8_t     outer, first, count;
};

// Calls `fn` with the group `g` of each record given (`fn(rec.bools, ...)` for Bools, and so on), the one place that maps a
// RecordGroup to the vector it names: a reader of a RecordField goes through it, so no group is skipped by a switch of its own.
// Every group is a vector<vector<T>>; the records may be const.
template <class F, class... Rec>
void VisitGroup(RecordGroup g, F&& fn, Rec&... recs) {
    switch (g) {
        case RecordGroup::Bools:      fn(recs.bools...); break;
        case RecordGroup::Floats:     fn(recs.floats...); break;
        case RecordGroup::Ints:       fn(recs.ints...); break;
        case RecordGroup::Strings:    fn(recs.strings...); break;
        case RecordGroup::Classes:    fn(recs.classes...); break;
        case RecordGroup::Vectors:    fn(recs.vectors...); break;
        case RecordGroup::Rotators:   fn(recs.rotators...); break;
        case RecordGroup::Transforms: fn(recs.transforms...); break;
        case RecordGroup::Bytes:      fn(recs.bytes...); break;
        case RecordGroup::Names:      fn(recs.names...); break;
    }
}

// ARRAY ELEMENT STRIDE is the 16-ALIGNED struct size, not the dump's raw `Size:` line.
// Fstruct_save embeds an FTransform, whose FQuat is 16-aligned, so the struct's own alignment
// is 16 and its element stride is the size rounded up to that -- which is what the SDK reports
// for every embedded Fstruct_save field. The engine walks every TArray<Fstruct_save>
// at THIS stride, so using the unrounded size reads element i+1's class at the wrong byte: a
// wild class pointer and a heap over-read, which is a crash from the second element onward.
// In a dump the bottom-line `Size:` is PropertiesSize; the per-field embedded `size:` is the
// stride.
inline constexpr int32_t kSaveStride   = 0x100;
// The record's own FIELD span: the last value group is a TArray, and every field ends inside this
// many bytes. The stride above is that rounded up to the struct's 16 alignment, and the difference
// is real padding. This is the bound a parameter frame is checked against before the codec reads or
// writes a record inside it -- the bytes past the span belong to whatever parameter the engine laid
// down next, so a frame with less than this much room after the offset is refused.
inline constexpr int32_t kSaveRecordBytes = 0xF8;
inline constexpr int32_t kMxStride     = 0x10;  // Fstruct_mX wraps a single TArray<X> @ +0; already 16-aligned
inline constexpr int32_t kSignalStride = 0x70;  // Fstruct_signalDataDynamic; no 16-aligned member

// A corrupt/uninitialized TArray Num must never drive a runaway loop or a giant reserve.
inline constexpr int32_t kMaxArr = 200000;

// ---- TArray primitives (shared by every struct-array walk) ----------------------------------

// A pointer that could plausibly be a live UObject/heap buffer: non-null, above the null page,
// 8-aligned, inside the Win64 user-address range. Rejects garbage misread as a pointer BEFORE
// the engine IsLive/NameOf derefs it (a wild pointer faults the whole game-thread tick).
inline bool PlausibleObjPtr(const void* p) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x10000 && (v & 0x7) == 0 && v < 0x7FFFFFFFFFFFull;
}

// A read TArray header, with a garbage header rejected to {nullptr, 0}.
struct Arr { const uint8_t* data = nullptr; int32_t num = 0; };
Arr ReadArr(const void* base, int32_t off);

// Write a UE TArray header {Data, Num, Max=Num} at base+off. (Max==Num is correct for a
// freshly-built array the engine will read then, on its next mutation, realloc wholesale.)
void WriteArrHeader(void* base, int32_t off, void* data, int32_t num);

// Replace the TArray at base+off, whose elements are `elemSize` bytes, with `count` elements from `data`, for an array of a
// LIVE object that is written again and again: into the array's own buffer when its capacity (Max) holds `count`, only
// Num moving; else into a new engine buffer, the replaced one released through the engine's allocator (EngineFree), which
// owns it. False, having written nothing, for a non-positive `elemSize`, a negative or past-cap count, a null `data` with a
// count, or an EngineAlloc failure. Game thread.
bool ReplaceArray(void* base, int32_t off, const void* data, int32_t count, int32_t elemSize);

// Allocate `count*elemSize` engine bytes, zeroed. Null (-> caller writes an empty array) on a
// zero count or an EngineAlloc failure (GMalloc unresolved). Zeroing makes every unset FString/
// FName/TArray field a valid empty (null,0,0) -- no garbage the engine could deref.
void* AllocZeroed(size_t count, size_t elemSize);

// FName read/write at a raw field address (empty string <-> NAME_None).
std::wstring ReadFNameAt(const void* base, int32_t off);
void WriteFNameField(void* dst, const std::wstring& leaf);

// ---- One live record's own fields, in place ---------------------------------------------------

// The key of the live Fstruct_save at `base` (empty for None), read without the rest of the record.
std::wstring ReadRecordKeyAt(const void* base);

// Whether the live Fstruct_save at `base` is of the prop row `name` (its names[0][0]), compared without making a string.
bool RecordNameIs(const void* base, const reflection::FName& name);

// One float, int or bool of the live record at `base`, at floats[outer][first], ints[outer][first] or bools[outer][first],
// written into the array's own buffer: no allocation, and the record's other fields stay as they are. False, having written
// nothing, when the group or the element is not there.
bool WriteFloatAt(void* base, size_t outer, size_t first, float value);
// The float WriteFloatAt would write. False, `value` untouched, when the element is not there.
bool ReadFloatAt(const void* base, size_t outer, size_t first, float& value);
bool WriteIntAt(void* base, size_t outer, size_t first, int32_t value);
bool WriteBoolAt(void* base, size_t outer, size_t first, bool value);

// ---- The record codec ------------------------------------------------------------------------

// Read one Fstruct_save at `base` into `rec`. Pure field reads + FName::ToString / FString copy
// (no UFunction dispatch). `rec` is overwritten field-by-field; pass a fresh record. A signal's photo (its PNG, 8.7 to
// 23 KB) is copied into the record unless `withImage` is false: a caller that reads a record only to name it or compare
// its other fields leaves it.
void ReadSaveRecord(const void* base, SaveRecord& rec, bool withImage = true);

// Write one Fstruct_save into the ZEROED 0x100 slot at `base`, constructing engine-OWNED
// TArrays via reflection::EngineAlloc (FNames interned, FStrings engine-minted, UClasses
// FindClass'd). The slot MUST be zeroed by the caller (AllocZeroed); any previous buffers it
// referenced are intentionally orphaned -- recursively freeing nested Fstruct_save sub-arrays +
// FString buffers is far more crash-prone than a bounded leak, and the engine never double-frees
// a buffer it has lost the pointer to. Buffers WE allocate are GMalloc-owned (EngineAlloc), so
// the engine's later Array realloc / GC free of them is allocator-matched.
// `load` governs how every class leaf (the record's own class and its `classes` group) resolves
// (see ClassLoad). The record's OWN class resolves through `ownClass`, the family of what the record describes (a prop
// unless the caller names another, e.g. a building piece); the `classes` leaves are classes it merely refers to.
// A record that carries its container's contents (SaveRecord::nestedCarried) has them written into a
// slot of this machine's GObjStack first, under the same `load`, and its index set to it.
// A signal's photo (its `image`, the PNG the laptop shows) rides its record both ways; a record that does not fit a
// transport's bound is refused whole by that transport, never cut: half a record through loadData is worse than none.
void WriteSaveRecord(uint8_t* base, const SaveRecord& r, ClassLoad load,
                     const class_resolve::Family& ownClass = prop::PropFamily());

// Resolves every class the record names (its own class, its `classes` leaves and its carried contents') under `load`,
// the loads a write would make. False when one answered Pending (the load budget of this tick is spent): a caller that
// can wait does so and writes once this answers true, when the write finds every class loaded. Game thread.
bool ClassesReady(const SaveRecord& r, ClassLoad load, const class_resolve::Family& ownClass = prop::PropFamily());

// ---- The GAME's own codec, on a LIVE actor --------------------------------------------------
//
// The two functions above read and write a record at a raw address. The two below get one FROM a
// live actor and give one back TO it, through the actor's own `getData` and `loadData`. That is
// the difference between a set of carried fields WE enumerate per class and the one the game
// serializes: a class that adds save state is carried without a line of our code changing.
//
// Both climb to the most-derived declaration, because reflection::FindFunction is exact-owner and
// the override is the whole point -- Aprop_floppyDisc_C::getData calls its parent's and then
// appends the disc's `data` and `readWrites`, so a call resolved at Aprop_C would return the base
// record and silently drop exactly the state this exists to carry.

// True when `actor`'s class declares a `getData` of its own somewhere below Aprop_C -- i.e. it
// serializes state beyond the base prop record. Resolved from the live class chain and cached per
// UClass, so it is a membership test the GAME answers; a hand-written class list would go stale
// the first time VOTV adds a save-backed prop. False for a non-prop or an unresolvable class.
bool OverridesGetData(void* cls);

// True when `cls` is Aprop_C or below it and declares no `getData` of its own below Aprop_C: its record is the base's alone,
// and every field of that rides the prop's spawn row, so there is no leaf state for ApplyRecord to apply (it refuses such a
// class). Unlike OverridesGetData it never turns false by the splice-convention check. False for a non-prop or an
// unresolvable class.
bool HasBaseRecordOnly(void* cls);

// Capture `actor`'s save record as the actor itself serializes it. False when `getData` does not
// resolve or the call fails.
// An actor's own record as the payload that carries it to another peer is the pair Relay, Moddy's
// VOTV mod, publishes as a rule's spawn payload on its README Blueprint page (docs/credits.md).
bool CaptureRecord(void* actor, SaveRecord& out);

// `actor`'s record as the game's own addObject files it: the most-derived `getData`, with no splice convention, since
// a put stores the record raw. False when `actor` is not a prop, `getData` does not resolve or the call fails.
bool CaptureOwnRecord(void* actor, SaveRecord& out);

// Whether `cls` is Aprop_C or a descendant of it: the classes a prop record can name. One walk of the class chain.
bool IsPropClass(void* cls);

// The prop's name, names[0][0] (Aprop_C::getData packs [name, nametag] as the first names group). False when the
// record has no such element: a record that came off the wire is never indexed without this.
inline bool RecordName(const SaveRecord& r, std::wstring& out) {
    if (r.names.empty() || r.names[0].empty()) return false;
    out = r.names[0][0];
    return true;
}

// The fields at which the RECEIVER's own values stand whatever an applied record says. Before the load, the receiver's
// record is captured by the class's own getData and its values at `fields` are written over the merged record, each
// group grown to the address (outer, then element) when the record is short there. When that capture fails or lacks an
// address nothing is written, ApplyRecord returns false and `refused` is set: a record is never applied unkept.
// `replaced` receives how many elements of the applied record differed from the receiver's own.
struct RecordKeep {
    std::vector<RecordField> fields;
    bool                     refused  = false;
    uint32_t                 replaced = 0;
};

// Hand a record back to `actor` through its own `loadData` -- the LEAF half of it only.
//
// Aprop_C::loadData restores the save Key, the two names, the four saved bools, the scale and the
// lifespan from whatever record it is handed, then re-runs `init()`, `physicsImpact->init()` and
// `setNametag()`. Taken at face value that is a primitive for rewriting any prop's identity and for
// destroying it through SetLifeSpan, and every one of those fields already rides the prop's spawn
// row, which is their authority. So the receiver's OWN base record is read first and spliced over
// the incoming one, ELEMENT by element over the base's own extent: what survives from `r` is
// exactly what Aprop_C::getData does not write, which is the leaf class's own save state and the
// only thing this pair exists to move -- including the TAIL of a group the base also writes, which
// is where a food keeps its temperature. Which elements those are is read off the base class at
// runtime, never listed here. Two dispatches: the base capture and the apply.
// `load` is forwarded to the write of the merged record (see ClassLoad).
// `keep` (see RecordKeep) names the fields at which the receiver's own values stand whatever `r` says.
bool ApplyRecord(void* actor, const SaveRecord& r, ClassLoad load, RecordKeep* keep = nullptr);

// The keep's rule on two records, no engine: into `rec`, every element `own` holds at `fields`. False, with `rec`
// untouched, when `own` lacks one of the addresses. `replaced`, when given, receives the count of elements of `rec` that
// differed (an element `rec` lacked counts as differing).
bool KeepFields(SaveRecord& rec, const SaveRecord& own, const std::vector<RecordField>& fields,
                uint32_t* replaced = nullptr);

// True while ApplyRecord runs: what a prop's own bodies do then is a record arriving, not a change to report.
// Game thread.
bool IsApplying();

// ---- the same dispatch, without the prop lineage ----------------------------------------------
//
// The pair above is the PROP codec: it resolves its verbs only for classes on the `Aprop_C` chain,
// and its apply splices the receiver's own base half over the sender's because for a prop the base
// fields already ride the spawn row. A class off that chain -- `Ahook_C` is an `Aactor_save_C`, and
// the two lineages part at `AActor` -- needs the same dispatch and neither the gate nor the splice,
// and it needs a CALLER-supplied UFunction because the lineage is what `VerbsFor` keys on.
//
// These are the dispatch half alone, so there is one implementation of it rather than a copy in
// every wrapper that serializes a non-prop. The lineage question, the splice and whatever
// authority the record's fields need belong to the caller, which is the only party that knows.

// Run `recordFn` (a `getData`-shaped UFunction with a `data` out-parameter) on `actor` and read the
// record it leaves in the frame. False if the frame has no `data` parameter of the right size or
// the call fails.
bool CaptureRecordVia(void* actor, void* recordFn, SaveRecord& out);

// Write `r` into `loadFn`'s `data` parameter and call it. THE RECORD IS APPLIED AS GIVEN: there is
// no splice here, so a caller handing this a record that came off the wire has already decided,
// field by field, which parts it is willing to take from the sender.
// `load` and `ownClass` are forwarded to the record write (see ClassLoad, WriteSaveRecord).
bool ApplyRecordVia(void* actor, void* loadFn, const SaveRecord& r, ClassLoad load,
                    const class_resolve::Family& ownClass = prop::PropFamily());

// Drop the per-class verb answers (level change / disconnect). The prop_C class itself is not dropped: class_ready sets it
// when it loads and again when it loads again.
void ResetCodecCache();

}  // namespace ue_wrap::save_record
