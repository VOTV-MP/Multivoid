// ue_wrap/core/reflection.h -- standalone UE4.27 reflection access. The engine globals and
// functions are resolved by AOB signature (no UE4SS import), then exposed as typed accessors over
// GUObjectArray and FName. No gameplay or network logic. Signatures and offsets are for the
// targeted game build and are re-derived when the mod is brought up against a new one.

#pragma once

#include "ue_wrap/core/reflection_props.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::reflection {

// UE4.27 FName (shipping, non-case-preserving): two int32s.
struct FName {
    int32_t ComparisonIndex;
    int32_t Number;
};

// UE4.27 FString, a TArray<TCHAR>: heap wide string plus count and capacity.
struct FString {
    wchar_t* Data;
    int32_t Num;
    int32_t Max;
};

// AOB-resolve GUObjectArray and FName::ToString in the main module. Idempotent; true once both
// are found.
bool Resolve();
bool IsResolved();

// The resolved ProcessEvent, for the detour to trampoline through (0 until Resolve succeeds).
uintptr_t ProcessEventAddr();
// The address of FName::ToString, 0 while unresolved.
uintptr_t FNameToStringAddr();

// Call a UFunction on `object` through UObject::ProcessEvent. `params` points to the function's
// parameter struct (inputs in, outputs and the return written back), nullptr for a
// parameterless function. False if ProcessEvent is unresolved, or if a dispatch with this call's
// object and function faulted while this was the innermost CallFunction and the detour absorbed it;
// a nested CallFunction's fault fails only that call. Game thread.
bool CallFunction(void* object, void* function, void* params);

// The detour's firewall, per fault it absorbs: fails the innermost CallFunction when the faulted
// dispatch has its object and function.
void NoteDispatchFault(void* object, void* function);

// True while the current thread is inside a CallFunction dispatch issued by our own code (a
// thread-local depth latch around the one ProcessEvent choke point), so an interceptor can tell
// mod-originated calls from the game's own; the context object cannot, since our re-arms target
// game objects.
bool InCoopDispatch();

// The call-attribution census (a dev instrument): when armed, CallFunction tallies its target
// UFunction so the dispatches our code authors per frame can be attributed to the polls that
// produce them. Off by default (one relaxed bool load).
void SetCoopCallCensus(bool on);
// Every dispatch CallFunction has issued, armed or not -- the reflected-call rate, read as a
// delta over a window rather than against uptime.
unsigned long long CoopCallCountTotal();
// Slot i's target UFunction and its cumulative count; false past the last populated slot.
bool CoopCallSiteAt(int i, void** outFn, unsigned long long* outCount);

// The FUObjectArray global's address, the base every slot and listener offset in the profile is
// applied to; 0 before Resolve.
uintptr_t ObjectArrayAddress();

// GUObjectArray.ObjObjects.NumElements, the count of allocated UObject slots.
int32_t NumObjects();

// UObjectBase* at an object index, or nullptr (slot empty or out of range).
void* ObjectAt(int32_t index);

// True if `obj` is still a live UObject: its GUObjectArray slot points back to it and it is not
// PendingKill or Unreachable. O(1). It reads obj->InternalIndex from the object's own memory, so
// it is safe only on a pointer still mapped: one the GC has purged faults here. For a raw UObject*
// cached past the current game-thread slice, use IsLiveByIndex with an index InternalIndexOf
// captured while the object was known live.
bool IsLive(void* obj);

// The purge-safe liveness check. `internalIdx` must have been captured while `obj` was known
// live. It validates only through the GUObjectArray slot at that index, never the object's own
// memory, so a freed or recycled slot no longer equals `obj` and returns false without faulting.
bool IsLiveByIndex(void* obj, int32_t internalIdx);

// The FUObjectItem.SerialNumber at a slot: an array read only, safe on any thread and after a
// purge. The engine assigns serials on demand (0 until a weak reference asks for one) and resets
// the slot's serial to 0 when the object finishes destroying, so a captured nonzero serial that
// no longer matches means the slot was recycled; 0 for an out-of-range index.
int32_t SlotSerial(int32_t internalIdx);

// The slot's serial, allocated if it has none: the engine's own weak-pointer rule, a fresh number
// from the array's master counter compare-and-swapped into the slot. Nonzero for any mapped slot,
// so a reference that captures it can never be fooled by a same-address successor in the same
// slot. 0 for an out-of-range index. Any thread.
int32_t AllocateSlotSerial(int32_t internalIdx);

// The EInternalObjectFlags bits of a slot's flags word (UE4.27). The kill pair is what
// IsLiveByIndex tests; the three loading-phase bits say the object is not yet the game thread's
// to read: built off the game thread and not handed over, still being loaded, or allocated
// with its class constructor not yet run.
namespace slot_flags {
inline constexpr int32_t Async               = 1 << 26;
inline constexpr int32_t AsyncLoading        = 1 << 27;
inline constexpr int32_t Unreachable         = 1 << 28;
inline constexpr int32_t PendingKill         = 1 << 29;
inline constexpr int32_t RootSet             = 1 << 30;
inline constexpr int32_t PendingConstruction = static_cast<int32_t>(0x80000000u);
inline constexpr int32_t Dying               = Unreachable | PendingKill;
inline constexpr int32_t NotYetReadable      = Async | AsyncLoading | PendingConstruction;
}  // namespace slot_flags

// The raw flags word at a slot: an array read only, safe on any thread; 0 for an out-of-range
// index.
int32_t SlotFlags(int32_t internalIdx);

// A UObject's InternalIndex, its stable slot in GUObjectArray. Dereferences `obj`, so only for
// an object known live; -1 for null. Cache it for a later IsLiveByIndex.
int32_t InternalIndexOf(void* obj);

// Resolve a TWeakObjectPtr {ObjectIndex, ObjectSerialNumber} to a live UObject*, or null. A slot
// read only: a stale pointer whose slot was recycled resolves to null, not to the new tenant
// (the serial compare does that). A PendingKill or Unreachable object is not live here either.
void* ResolveWeakObject(int32_t internalIdx, int32_t serial);

// The raw EInternalObjectFlags word at a UObject's slot, the field IsLiveByIndex tests, exposed
// whole so a diagnosis can tell PendingKill (marked, GC not yet there) from Unreachable
// (mid-purge); the bit names are in slot_flags. Reads obj's InternalIndex, so `obj` must be
// mapped. 0 for null or out of range, indistinguishable from "no flags": a diagnostic
// accessor, not a gate.
int32_t InternalFlagsOf(void* obj);

// The root-set primitives. A subsystem holds a `ue_wrap::GcPin` (ue_wrap/core/gc_pin.h) rather
// than calling these as a pair: the pin releases from its destructor, where a hand-written
// release conditioned on a liveness test once skipped exactly the teardown that needed it and
// leaked 871 rooted actors and a whole UWorld. `.github/ci/gc_pin_gate.ps1` polices direct
// callers.
// Mark a UObject as part of the root set so the GC never collects it. A C++ static void* is
// not a reachable reference for the GC scan, so an unrooted runtime-constructed object is
// reaped on the next pass and the cached pointer dangles. Sets EInternalObjectFlags::RootSet on
// the object's FUObjectItem flags word. False if obj is null or its index is out of range.
bool AddToRoot(void* obj);

// Clear the RootSet flag, making `obj` GC-eligible again; a destroyed-but-still-rooted object
// leaks its slot forever. A pure slot-flag clear, no dispatch and no game-thread requirement,
// but it reads the object's InternalIndex and walks GUObjectArray, so it is not safe at process
// teardown; `GcPin` owns that concern (its Release stands down once `StopReleases` has run) and
// is the only caller. False if obj is null, its slot was recycled, or the index is out of range.
bool RemoveFromRoot(void* obj);

// Mark an object of ours for destruction now, as UObject::MarkPendingKill does: its slot's
// PendingKill bit set, so every weak reference to it -- the latent action manager's included, which
// then drops the object's pending Delays -- resolves to nothing at once, and the next GC collects it.
// Refused for a rooted object (release its GcPin first), and for an actor or a component, which go
// through DestroyActor; for an object nothing of the engine holds strongly, such as a widget never
// added to a viewport. False if obj is null, refused, its slot was recycled, or the index is out of
// range.
bool MarkPendingKill(void* obj);

// UObjectBase accessors, reading the standard UE4.27 fields by the offsets sdk_profile.h names.
const FName& NameOf(void* uobject);   // NamePrivate
void*        ClassOf(void* uobject);  // ClassPrivate
void*        OuterOf(void* uobject);  // OuterPrivate

// Lookups by name. All match on the object's NamePrivate (the leaf name, not a path). Where a class
// is named, the answer comes from the object index once it has seeded and the caller is the game
// thread (ClassIndex): a miss walks nothing and counts every birth the engine has announced. Off the
// game thread, before the seed, and inside a drain for what the index cannot complete there, they
// walk GUObjectArray instead, as does FindObject with no class name (FindClass caches a walk's hit).
// Where two classes share a name, the index answers with the newest listed one (after a world change
// the older one is the one dying), with one no drain has listed only when none of the name is listed,
// and a walk with the lowest slot; FindObject with a class name looks at that one class's objects.
// The index never hands out an unreachable object; an object marked for death, and an instance still
// being built, it does hand out, as a walk does: the caller checks liveness. FindFunction reads the
// class's own function list. A class's default object is read from the class (DefaultObjectOf).

// First object whose name is `name`; with a non-null `className`, its class name must match
// too.
void* FindObject(const wchar_t* name, const wchar_t* className = nullptr);

// A UClass by name (its meta-class is Class, BlueprintGeneratedClass or similar), e.g.
// FindClass(L"mainPlayer_C"). A class still being loaded is not found yet: its function list and
// its properties are linked as its load finishes.
void* FindClass(const wchar_t* className);

// True when `obj` is a class object, judged by its meta-class's name ("...Class").
bool IsClassObject(void* obj);

// True when `obj` is a class's default object (RF_ClassDefaultObject).
bool IsDefaultObject(void* obj);

// The default object of `cls`, read from the class's own pointer (UClass::ClassDefaultObject): null when
// `cls` is null or holds none yet, and when what it holds is not a live object of the class. `cls` must
// be a live class. Costs two reads and a slot check.
void* DefaultObjectOf(void* cls);

// The object index's answers to the finders. The index hands its table in once it has seeded, so
// this layer asks it without including it.
struct ClassIndex {
    // Seeded, and this is the game thread: the other two are asked only then.
    bool (*usable)();
    // The class named `name`, the newest loaded one; with `loadingToo`, one still loading where no
    // loaded one is. Null with `*sure` false: the index cannot tell now.
    void* (*classByName)(const wchar_t* name, bool loadingToo, bool* sure);
    // Visits every object of exactly `cls`, default objects included, in no order; one may come twice. The
    // visitor only reads. False, and nothing visited: the index cannot tell now.
    bool (*eachOf)(void* cls, void (*visit)(void* ctx, void* obj, int32_t index), void* ctx);
};
void SetClassIndex(const ClassIndex* index);

// A UFunction named `funcName` declared by `owningClass`, read from the class's own function list
// (UStruct::Children), never the object array; it does not climb to super classes. This answers WHICH
// CLASS DECLARES IT, the right question for a declaration census and for a hook that must not reach a
// sibling class. `owningClass` must be live, since the list is read through it: a Blueprint class dies
// with its world and its address can be reused, so a class held across a world change is found again
// (object_index::ClassByName, or a CachedObjRef) rather than passed as it was kept.
void* FindFunction(void* owningClass, const wchar_t* funcName);

// The UFunction an instance of `cls` would DISPATCH for `funcName`: the declaration on `cls` if it
// has one, else the nearest ancestor's. This is the question a HOOK asks, and the two differ: a
// class that declares nothing resolves to null through FindFunction, so a seam registered that way
// never installs and reports nothing, which reads exactly like a verb that never fires.
//
// `outDeclaringClass` receives the class the result is declared on, and a caller must read it: when
// it is not `cls`, that one UFunction serves every class under the declarer, so a hook on it fires
// for the siblings too. Either cover them deliberately or filter on the instance in the callback.
// Cost is one read of each hop's function list, a name rendered per entry compared; a path that
// asks on every call takes the memoised form below.
// The climb stops after 16 hops, which no chain in this cook approaches; null means the name is
// declared nowhere on the chain, which for a leaf class usually means it is native.
void* FindDispatchFunction(void* cls, const wchar_t* funcName, void** outDeclaringClass);

// The same answer, memoised per (class, name), for a path that asks more than once per class --
// a verb driven on every interaction rather than resolved once at install. The class and the
// function are held by slot and serial, so neither a freed UFunction nor a stranger recycled at its
// address is served after a world unload, and a miss is served as a miss while its class lives. It
// does not report the declaring class: a caller that has to know already had to ask once, uncached.
// Game thread only.
void* FindDispatchFunctionCached(void* cls, const wchar_t* funcName);

// First object whose class name is `className` in object-array order, skipping nulls and the class
// default object. There is NO liveness test and no world filter: after a menu-to-game cycle the departed
// world's instance sits at a lower index and wins -- it once handed a joiner a save serialised from a
// gamemode whose world no longer existed. One-of-a-kind objects come from ue_wrap/world/world_singleton
// instead; a site that can run across a world change compares world_identity::WorldOf against
// CurrentWorld.
void* FindObjectByClass(const wchar_t* className);

// The Class Default Object of a class given by name: the class found as above, one still loading
// counting, then its own pointer (DefaultObjectOf). Static BlueprintCallable UFunctions are dispatched
// on it. A walk passes over a class still loading, so off the game thread or before the seed such a
// class answers null: ask again.
void* FindClassDefaultObject(const wchar_t* className);

// Count of live instances whose class name is `className`, skipping the CDO.
int32_t CountObjectsByClass(const wchar_t* className);

// All live instances whose class name is `className`, skipping the CDO, in object-array order. It
// copies the list, and walks the object array where the index cannot answer: one-shot or low-rate
// use only, never per frame.
std::vector<void*> FindObjectsByClass(const wchar_t* className);

// Allocation-free name compares. ToString constructs a std::wstring per call plus the engine's
// FString render, and a GUObjectArray walk calling it per object is a quarter-million
// allocations per walk. These compare against the per-thread scratch buffer instead, with the
// same match semantics as `ToString(name) == expected`.
bool NameEquals(const FName& name, const wchar_t* expected);
bool NameStartsWith(const FName& name, const wchar_t* prefix);

// A discovered object, from the child enumerator.
struct ObjectRef {
    std::wstring name;
    std::wstring className;
    void* object;
};

// All UObjects whose Outer is `outer` (an actor's default subobjects: its components live
// here). A linear walk, for one-time inspection.
std::vector<ObjectRef> ChildObjectsOf(void* outer);

// A debug probe for UStruct::SuperStruct's byte offset: scans the Actor class for the qword
// equal to the Object class pointer and logs the match. Pointer compares only.
void DebugProbeSuperStructOffset();

// One SuperStruct hop: the immediate parent UStruct of `cls`, nullptr at the chain root. The
// primitive for a caller that must climb the chain itself (resolving a UFunction on the
// declaring ancestor, since FindFunction is exact-owner); keeps the SuperStruct offset in this
// layer.
void* SuperStructOf(void* cls);

// True iff `cls` or any ancestor within `maxHops` matches any of `bases[0..nBases)`. All bases
// are checked per hop, so the chain is walked once. Gameplay code uses this rather than its own
// hop loop, so the SuperStruct offset stays in this layer.
bool IsDescendantOfAny(void* cls, void* const* bases, size_t nBases,
                       int maxHops = 16);

// The object's class name as a string ("" if null).
std::wstring ClassNameOf(void* uobject);

// FName to wide string through the engine's FName::ToString.
std::wstring ToString(const FName& name);

// The same render, for a name read out of memory nobody validated (a row of an engine table): false, `out` empty, when the
// name renders as nothing or the engine faults on an index past its name table. There is no count of the name table to
// bound the index against in ue_wrap (the pool is not resolved), so the engine's own fault is what is caught. Any thread.
bool TryToString(const FName& name, std::wstring& out);

// Free an engine-allocated buffer through FMalloc::Free (GMalloc): only for memory the engine
// allocated (an FString or FText buffer an engine UFunction wrote into our frame), never CRT or
// `new` memory. A no-op until Resolve has located GMalloc. Any thread; FMalloc::Free is
// internally synchronised.
void EngineFree(void* enginePtr);

// Allocate `size` bytes on the engine heap through FMalloc::Realloc(nullptr, size, align), the
// vtable slot the signature is matched from (Realloc(null, n) is Malloc(n)). `align` 0 means
// the default 16. Only for a buffer the engine must later own and free (a TArray the game's
// load, save or GC will read and release); pair with EngineFree otherwise. Null until GMalloc
// is resolved or on a zero size. Any thread.
void* EngineAlloc(size_t size, uint32_t align = 0);

// The boot health check: logs the game and engine version, resolves every primitive, then
// validates them functionally (a name round-trip, known-class lookups) and prints a verdict; on
// a new game build it names the failing signature or offset instead of crashing later. Returns
// the number of failed checks, 0 when the profile matches this build. The danger it catches is
// not a null pointer (game_thread::Install already refuses one) but an AOB that matched the
// wrong site: non-null, wrong, and visible only to the functional checks. Callers act on a
// non-zero result.
int RunHealthCheck();

// The health check's function-level check (K2_SetActorLocation on Actor), run by the boot after it has waited for the engine
// object: before then a class's functions may not be built yet. Returns the number of failed checks; callers act on non-zero.
int RunFunctionCheck();

}  // namespace ue_wrap::reflection
