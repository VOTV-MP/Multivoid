// ue_wrap/core/object_index.h -- which objects of each class exist, kept current by the engine's
// own create and delete notifications rather than by walking the object array.
//
// Seeded once from the live array on the game thread, then maintained by the events
// uobject_listeners drains: a birth links the slot into its class's list, a death unlinks it. The
// drain runs a tick or more behind the engine, which meanwhile hands a dead object's slot, and often
// its address, to its next allocation, so a pointer cannot tell the object an event named from a new
// tenant: a birth is linked, and an entry handed out, only while the slot holds the pointer, the
// object is not unreachable and its class is still the listed one. Membership means "allocated in
// the array": a member may be under construction, on the loading thread, or marked for death; the
// slot's flags (reflection::slot_flags) say which, and every reader checks them. An unreachable
// object is unsafe the moment its bit is set, since a purge thread beside the game thread frees
// exactly those. The notifications are the engine's own; uobject_listeners.h names where UE4SS
// registers on the same lists.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ue_wrap::object_index {

// Register the listeners, and the drain as the game-thread dispatcher's share: before every frame's
// posted tasks, from the first after boot, and inside a level load at outermost dispatches, the index
// applies the engine's notifications up to its per-drain budget, so after a level load it trails for a
// few frames. Idempotent; false until reflection has resolved. The seed
// runs on the first Drain, so events recorded between the two are folded in rather than lost.
bool Install();

// Apply the queued events, seeding first; budgeted per call: each frame calls it once, before its
// tasks, and a level load, which runs no frame, in shares, so a load's backlog spreads instead of
// landing whole on one call. Returns the number of events applied. Game thread; re-entry from inside
// a drain applies nothing.
size_t Drain();

bool IsSeeded();

// Hand reflection's finders the index's answers (reflection::SetClassIndex). Once, at boot beside Install: they ask only on
// the game thread once the index is seeded, and walk the object array until then.
void AnswerFinders();

// True while the drain's callbacks run (a listener's OnClassLoaded, a class_ready `ready`): the engine's object array is
// being walked, so a callback there may read and may not create or destroy an object; it posts the work to the game thread
// instead. engine::DestroyActor and the spawn wrappers assert it false. Game thread.
bool InDrain();

// The events the last drain took from the engine's notifications and left for the next, being over
// its budget: zero when, as of that drain, the index held every birth and death the engine had
// announced. After a level load it stays above zero for a few frames, and an object born in the
// load may be missing until then: the events apply in order, so at zero every one is in. Game thread.
size_t Backlog();

// The births the engine has announced and no drain has applied, at this instant: a level load leaves many. It
// moves what the listeners queued behind the pending events, as a finder does, and applies nothing; it costs a
// pass over them. Zero before the seed and inside a drain. Game thread.
size_t UnappliedBirths();

using InstanceFn = void (*)(void* ctx, void* obj, int32_t index);
using ClassFn    = void (*)(void* ctx, void* cls, void* anyInstance);

// Every live instance of exactly `cls` (not its subclasses), in no particular order: each entry's
// slot still holds it, it is not unreachable, and its class is `cls`. Returns the count handed out.
// Game thread; the callback must not create or destroy objects.
size_t ForEachInstance(void* cls, InstanceFn fn, void* ctx);

// Every class with at least one such instance, with one of them. Same contract.
size_t ForEachClass(ClassFn fn, void* ctx);

// Every live instance of `base` or of any class descending from it (16 hops at most): ForEachInstance over each listed
// class whose parent chain reaches `base`, so a Blueprint subclass with no body of its own is met with its parent's.
// Same contract; a walk of the listed classes per call.
size_t ForEachInstanceOfKind(void* base, InstanceFn fn, void* ctx);

// Every instance of each loaded class `accept` takes, copied, in slot order, for a caller that would else
// walk the object array. `accept` is asked once a class, with one of its instances. Default objects and
// objects still loading or dying are left out. It counts the births no drain has applied and applies none;
// before the seed and inside a drain it walks the object array. The list is a copy, so the caller may
// create or destroy objects as it goes and re-checks liveness when it does. Game thread; event or 1 Hz
// rate. `accept` may ask a finder; it must not drain (Drain, DrainAll): it is asked while the lists are walked.
std::vector<void*> InstancesWhere(bool (*accept)(void* cls, void* anyInstance));

// A number that moves whenever a class gains its first listed instance or loses its last. ClassByName
// answers null while a class loads, and the class finishing moves no number, so a list derived from
// the class set and keyed on a looked-up class is rebuilt when the number moves or when the lookup's
// answer changes. Game thread.
uint64_t ClassSetVersion();

// Every class object the index has listed, in the order listed (a class loaded again is listed again):
// a log a consumer reads on from where it stopped, to meet every class once as it loads, with no walk.
// ClassLogAt answers the class at a position while it is listed (null once it is unlisted, or its slot
// holds another object), and says whether it has finished loading (its functions linked). The log only
// grows, a few bytes per class load of the process. Game thread.
size_t ClassLogSize();
void*  ClassLogAt(size_t position, bool* loaded);

// A number that moves whenever a class object is unlisted: a class unloaded, its functions and their
// scripts freed with it. A pointer to one of them read since the last move is still the object it was.
// Game thread.
uint64_t ClassUnlistVersion();

// The identity of `cls`'s current listing: 0 when the index does not list it, else a number no other listing of
// any class ever has, so a class unlisted and listed again, even at the same address, answers a new one. A holder
// of a pointer to a class, and of what it derived from the class, compares this with the value it stored: equal
// means that class was neither unloaded nor loaded again, whatever other classes did (ClassUnlistVersion moves
// for any). Never reads through `cls`, so a pointer to a class unloaded since is safe to ask. O(1), no
// allocation. Game thread (asserted), like the rest of the listing state.
uint64_t ClassListingId(void* cls);

// The loaded class whose short name is `name`, compared without case as the engine compares names:
// a class object the index holds, found in one lookup whether or not the class has an instance.
// Null when no such class is loaded, or while it is still being loaded. Where two listings of one
// name stand at once (a world's class and its successor, or two packages), the newest loaded one.
// Game thread.
void* ClassByName(const wchar_t* name);

// The short name the index lists the class object `cls` under now, or null when it lists no such class. `cls` is read only
// while its listed slot holds it: a pointer to a class unloaded since answers null, its death applied or not. The text is
// the index's own, valid until the next drain or the class's unlisting, so a caller compares it at once and keeps no
// pointer to it. No allocation. Game thread (asserted).
const wchar_t* ClassListedName(void* cls);

// Every birth and death of a listed object, and every class's first appearance and last departure, at the drain
// that applies it, for a consumer that keeps its own index of a few classes as current as this one. Each
// listener is called in registration order, and an event is delivered in one order to all of them:
//   a birth that makes its class's count 1: every OnClassAppeared (the class, with that first instance), then
//     every OnCreated;
//   a death, or a slot's tenant replaced before its own death drained: every OnDeleted, then the unlink, then,
//     when the class lost its last instance, every OnClassGone.
// OnDeleted carries the class the slot was listed under. Seeded objects are not reported as births: the seed
// walk calls OnClassAppeared once per class with its first instance, and a listener enumerates the instances
// it needs with ForEachInstance when it starts. A late listener meets every listed class once at its add (each
// class with a readable instance, the same pair the seed gives), then the live ones; a listener added before
// the seed hears them from the seed walk, not twice. A death's object may already be freed: compare its pointer,
// never read through it. A callback must not create or destroy objects. Any number; a second add of the same
// callbacks and ctx is a no-op; false for a listener with no callback, and inside a drain (the drain walks
// the list by position). Game thread.
struct Listener {
    // The engine keeps its own create and delete listeners as lists (FUObjectCreateListener, ported in
    // ue_wrap/core/uobject_listeners; UE4SS registers on them at reference/RE-UE4SS/UE4SS/src/GUI/LiveView.cpp:809), and
    // Source keeps entity listeners the same way (reference/source-sdk-2013/src/game/server/entitylist.h:343,
    // IEntityListener).
    void* ctx;
    void (*OnCreated)(void* ctx, void* obj, void* cls, int32_t index);
    void (*OnDeleted)(void* ctx, void* obj, void* cls, int32_t index);
    void (*OnClassAppeared)(void* ctx, void* cls, void* firstObj) = nullptr;
    // A class with no readable instance at the add (or at the seed) is never announced, yet its Gone arrives when it
    // empties: OnClassGone must tolerate a class its listener never met.
    void (*OnClassGone)(void* ctx, void* cls) = nullptr;
    // Once per listing of a class, when that listing reads loaded (its functions linked): in the drain that lists it when it
    // already does, else in the first later drain that finds it so, after that drain's other events. A listing unlisted before
    // it loaded is never announced; a class loaded again is a new listing, announced again. A late listener meets every listing
    // already announced once at its add, and a listing still waiting reaches it with the rest. This is a check, not an event:
    // the engine announces no load finish (the flag clears inside its native loader, which neither the create and delete lists,
    // the script gate nor ProcessEvent sees), so the index looks at the listings still waiting once per drain, and only while
    // there are any. MTA's model streaming is a pulse check too (CStreamingSA.cpp, HasModelLoaded).
    void (*OnClassLoaded)(void* ctx, void* cls) = nullptr;
    // Once when a listed class object is unlisted (its listing ends: the class unloaded, or its slot reused), with the
    // listing's identity, the number ClassListingId answered while it was listed. The listing is already gone when the
    // callback runs, so ClassListingId(cls) answers 0 (or a newer listing's id at the same address): the holder of what it
    // derived from the class compares `listingId` with the one it stored. Never read through `cls`; the class is freed or
    // about to be. Delivered in the drain that applies the death, in registration order, even for a listing that was never
    // announced loaded. A holder drops what it took from the class here, and takes it again when the next listing is announced.
    void (*OnClassUnlisted)(void* ctx, void* cls, uint64_t listingId) = nullptr;
};
// A late add is one walk of the listed classes on the game thread.
bool AddListener(const Listener& l);

// Take back a listener added with the same fields: false when none matches, and inside a drain (a callback may not
// change the list the drain is walking). For a short-lived reader, such as a drill waiting on one birth. Game thread.
bool RemoveListener(const Listener& l);

// Whether the object a delete event names is gone: true unless the slot at `index` still holds `obj`, it is not unreachable and
// it is of `cls`, the class the event names. A new object of ANOTHER class in the same slot at the same address is dead too; a
// successor of the same class is the one case that reads alive. The drain lags the engine, which meanwhile hands a dead object's
// slot, and often its address, to its next allocation, so a listener that keys its own table by the pointer stores the
// object's internal index when it inserts it and acts on a delete event only when the stored index equals the event's and this
// holds. Game thread.
bool IsDeadTenant(void* obj, int32_t index, void* cls);

// Apply every event the engine has announced, past the per-drain budget: after it the index holds every birth
// and death up to this call, so a reader whose "not there" must be true at this instant asks for it. It lands
// a level load's backlog on one task, which the budget exists to spread, so it answers a miss, never a tick.
// Returns the events applied, or SIZE_MAX when it could not run: off the game thread, before Install, or
// inside a drain (a listener's callback). Its calls, events and slowest call are in the
// 60 s summary.
size_t DrainAll();

// The parity instrument: the live array against the index, inside one game-thread call. Live
// objects the index lacks are re-checked after a second drain, so a birth in flight during the
// walk does not count; entries the array no longer confirms count as they are.
struct Parity {
    size_t liveNotIndexed;
    size_t indexedNotLive;
    size_t misclassed;   // entries whose live object is of another class than the one listed
    size_t objects;      // entries in the index
    size_t classes;      // classes with at least one entry
};
Parity DebugCompareWithWalk();

// A boot check of the class listing identity (ClassListingId), the listener list and the load announce on fake class
// objects, a fake name and a fake log lookup driven through the listing functions, so it needs no engine: listed,
// unlisted, listed again at the same address, a second class unlisting, an address listed under two slots, and
// the announce and the late replay of OnClassLoaded. Run before Install; it leaves no entry
// behind, and advances ClassUnlistVersion by 8 (no reader holds its absolute value). It runs on the boot thread
// and calls a game-thread accessor, silent there only because the game thread is not yet known: it must stay
// before Install.
// Logs "object_index selftest ALL PASS (<n> checks)" or one FAIL line per check.
bool RunSelftest();

// Red arm of coop/dev/object_index_probe: while on, a listener added with class callbacks silences the class callbacks of every
// listener added before it, which reproduces the one-slot observer defect the listener list removed. Off by default.
// Game thread.
void DebugSetSingleSlot(bool on);

// Red arm of coop/dev/class_ready_drill: while on, a listing that reads loaded leaves the waiting set with no OnClassLoaded
// announced to anyone. Off by default. Game thread.
void DebugSetAnnounceOff(bool on);

// Test hooks: coop/dev/recycled_slot_drill stages a recycled slot through them. Game thread.
// Unlink whatever the slot lists; nothing when it lists nothing.
void DebugUnlinkSlot(int32_t index);
// Apply a birth as a drain applies one, through the same checks.
void DebugApplyCreate(void* obj, void* cls, int32_t index);
// What the slot lists, read raw with no hand-out check; false when it lists nothing.
bool DebugSlotListing(int32_t index, void** obj, void** cls);
// List `obj` under `cls` with no check at all: the state a queued death leaves when the slot's next
// tenant took the same address before the drain.
void DebugListUnchecked(void* obj, void* cls, int32_t index);

}  // namespace ue_wrap::object_index
