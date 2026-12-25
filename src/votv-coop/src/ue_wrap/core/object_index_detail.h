// ue_wrap/core/object_index_detail.h -- PRIVATE seam between the object_index translation units:
// object_index.cpp (the index, the class listing, the pending events and the class births among them, the
// listener fan-out), object_index_find.cpp (the answers to a search, built on the former, which never calls
// it) and object_index_selftest.cpp (the boot check, on fake classes). Not public API.

#pragma once

#include "ue_wrap/core/class_name_key.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/uobject_listeners.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ue_wrap::object_index::detail {

// Every class object listed, in the order listed (ClassLogSize / ClassLogAt).
struct ListedClass {
    int32_t index;
    void*   obj;
};

// A class object listed under a name: its slot, and the FName the object had when it was listed.
struct NamedSlot {
    int32_t          index;
    reflection::FName name;
};

inline bool SameFName(const reflection::FName& a, const reflection::FName& b) {
    return a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number;
}

// Whether a slot's tenant is the object an event or an entry names.
enum class Tenant { Named, Gone, Recycled };

// Game thread only, all of it.
extern bool                                                                   g_seeded;
extern bool                                                                   g_draining;
extern std::vector<Listener>                                                  g_listeners;
extern std::vector<ListedClass>                                               g_classLog;
extern std::unordered_map<int32_t, size_t>                                    g_classLogPosBySlot;
extern std::unordered_map<void*, size_t>                                      g_classLogPosByObj;
extern std::vector<size_t>                                                    g_loadWaiting;
extern std::unordered_map<std::wstring, std::vector<NamedSlot>, ClassNameHash, ClassNameEq> g_classSlotsByName;
extern std::unordered_map<int32_t, std::wstring>                              g_classNameBySlot;

void ListClassNamed(int32_t index, void* classObj, std::wstring key, reflection::FName name);
void UnlistClassName(int32_t index);
bool GoneFromSlot(void* held, bool unreachable, void* obj);
Tenant LiveTenant(void* liveCls, void* cls);
void NotifyClassAppeared(void* cls, void* firstObj);
void NotifyClassGone(void* cls);
void NotifyClassUnlisted(void* cls, uint64_t listingId);

// What stands in a listed slot now: the object, its FName in `*now`, or null. ReadListedSlot reads the engine (null once
// the slot no longer holds the object linked there); the boot check passes a fake.
using SlotRead = void* (*)(int32_t slot, reflection::FName* now);
void* ReadListedSlot(int32_t slot, reflection::FName* now);
// The object a listing answers with: the one in its slot while it carries the FName it was listed with, else null. The
// only way a lookup by name, either direction, reaches a listed object.
void* NamedTenant(const NamedSlot& listed, SlotRead read);
// The name the slot's listing gives `cls`, while NamedTenant answers `cls`; null otherwise.
const wchar_t* ListedNameOf(int32_t slot, void* cls, SlotRead read);
// The events heard and not applied: moves what the listeners queued behind the pending ones and applies
// nothing. The range is valid until the next drain or call. False inside a drain, which holds a
// reference into the pending events.
bool UnappliedEvents(const uobject_listeners::Event** first, size_t* count);
// A birth that still reads as reported: its slot holds the object, not unreachable, of the class it
// was born with.
bool StillBorn(const uobject_listeners::Event& ev);
// An unapplied birth of a class object, and its event's place in the order heard since boot.
struct ClassBirth {
    uint64_t                 number;
    uobject_listeners::Event ev;
};
// The class births no drain has applied, oldest first, from the events UnappliedEvents would hand out: a name no
// listed class answers is looked for among these, not among every unapplied birth (a level load leaves tens of
// thousands). Each event is looked at once; one still loading stays. Null inside a drain.
const std::vector<ClassBirth>* WaitingClassBirths();

// The read of one log position the announce and the replay make: ClassLogAt in the drain, a fake in the boot check.
using LogLookup = void* (*)(size_t position, bool* loaded);
void AnnounceLoaded(LogLookup lookup);
void ReplayLoadedTo(const Listener& l, LogLookup lookup);

}  // namespace ue_wrap::object_index::detail
