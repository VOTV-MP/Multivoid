// ue_wrap/core/object_index_detail.h -- PRIVATE seam between the object_index translation units:
// object_index.cpp (the index, the class listing, the pending events, the listener fan-out),
// object_index_find.cpp (the answers to reflection's finders, InstancesWhere) and object_index_selftest.cpp
// (the boot check, which drives the listing and the fan-out on fake classes). Not public API.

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

// The object of a listed slot while the slot still holds the one linked there, else null.
void* ListedTenant(int32_t slot);
// The class every class's class derives from; null before a meta-class is known.
void* ClassOfClasses();
// Events are numbered in the order heard, from boot: the number of the first UnappliedEvents hands out.
uint64_t FirstUnappliedNumber();
// A drain applied every event numbered below `number`: the finders forget the class births among them.
void DropClassBirthsBelow(uint64_t number);

// The class named `name` among the listed ones: the newest listed loaded one, else null with `*loading`
// (when given) set to one of the name still being loaded, if any.
void* ListedClassByName(const wchar_t* name, void** loading);
// The events heard and not applied: moves what the listeners queued behind the pending ones and applies
// nothing. The range is valid until the next drain or call. False inside a drain, which holds a
// reference into the pending events.
bool UnappliedEvents(const uobject_listeners::Event** first, size_t* count);
// A birth that still reads as reported: its slot holds the object, not unreachable, of the class it
// was born with.
bool StillBorn(const uobject_listeners::Event& ev);
// The finders' table, handed to reflection at the seed.
extern const reflection::ClassIndex kClassIndex;

// The read of one log position the announce and the replay make: ClassLogAt in the drain, a fake in the boot check.
using LogLookup = void* (*)(size_t position, bool* loaded);
void AnnounceLoaded(LogLookup lookup);
void ReplayLoadedTo(const Listener& l, LogLookup lookup);

}  // namespace ue_wrap::object_index::detail
