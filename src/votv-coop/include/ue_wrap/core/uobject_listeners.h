// ue_wrap/core/uobject_listeners.h -- the engine's own report of every UObject birth and death.
//
// FUObjectArray keeps two listener lists. AllocateUObjectIndex calls every create listener on the
// thread constructing the object, the instant its slot is taken; ConditionalFinishDestroy calls
// every delete listener under the array's lock, at purge time, before the slot is freed. This
// module registers one of each, appended to the engine's arrays the way the engine's own
// registrars append (no engine function is called), and turns both notifications into a queue
// the game thread drains. A callback runs inside the engine with the object half-built (create)
// or half-destroyed (delete), so it records the pointer, the class and the slot index and nothing
// else; every read that needs the object waits for the drain.
// Both lists are the engine's own. UE4SS registers on them through its wrapper: on both at
// reference/RE-UE4SS/UE4SS/src/GUI/LiveView.cpp:809, on the delete list at
// reference/RE-UE4SS/UE4SS/src/Mod/LuaMod.cpp:5728. Links: docs/credits.md.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ue_wrap::uobject_listeners {

struct Event {
    void*   obj;      // the UObject; valid at the drain only if the slot at `index` still holds it
    void*   cls;      // its class, read at a birth; null for a death (the slot names it)
    int32_t index;    // its GUObjectArray slot
    bool    created;  // false = deleted
};

// Register with the engine and start recording. Idempotent; false until reflection has resolved
// the array and the engine heap. Any thread: the delete list is appended under the engine's own
// lock, the create list with the store order its lock-free reader tolerates.
bool Install();

// Stop recording and drop what is queued. The listener objects stay registered until the engine's
// own shutdown, where each removes itself; there is no re-install.
void Uninstall();

// Boot only, the boot thread, one wait at a time, after Install: blocks until an object whose class is `cls`, or a class
// derived from it, exists -- one born already counts (the object array is scanned once after the create callback is told
// what to look for, so no birth falls between the two). The class default object does NOT count (RF_ClassDefaultObject):
// PreInit builds those in an order that says nothing of its progress. That every compiled-in class has its functions built
// once the engine object exists is MEASURED on the rig (a peer's Conv_StringToName was absent, and present after a 34 ms
// wait); the engine source is unread. There is no bound on the verdict: a wait on a count or a clock says nothing about the
// engine's own progress. After 10 s the wait logs one line and goes on waiting; the line is diagnostic only.
// Born: such an object exists. NotArmed, without waiting: `cls` is null or the listeners were never registered, so no birth
// would be reported. ShutDown: the engine's shutdown reached the listeners, or Uninstall ran, before or during the wait; both
// wake it, so a process that exits mid-boot does not hold its boot thread.
// Callback cost: one atomic pointer load per birth while no wait is active; during the wait, one flags read and the class's
// SuperStruct chain per birth (a pointer compare per hop).
enum class BirthWait { Born, ShutDown, NotArmed };
BirthWait WaitForBirthOf(void* cls);

// Move every event recorded since the last call to the back of `out`, in the order the engine
// reported them. Returns the number moved. Game thread.
size_t Drain(std::vector<Event>& out);

struct Stats {
    uint64_t created;    // create notifies recorded since Install
    uint64_t deleted;    // delete notifies recorded since Install
    size_t   highWater;  // the deepest the queue got between two drains
};
Stats GetStats();

}  // namespace ue_wrap::uobject_listeners
