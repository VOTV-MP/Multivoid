// ue_wrap/core/object_index_detail.h -- PRIVATE seam between the two object_index translation units:
// object_index.cpp (the index, the class listing, the listener fan-out) and object_index_selftest.cpp (the boot
// check, which drives the listing and the fan-out on fake classes). Not public API.

#pragma once

#include "ue_wrap/core/class_name_key.h"
#include "ue_wrap/core/object_index.h"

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
extern std::unordered_map<std::wstring, std::vector<int32_t>, ClassNameHash, ClassNameEq> g_classSlotsByName;
extern std::unordered_map<int32_t, std::wstring>                              g_classNameBySlot;

void ListClassNamed(int32_t index, void* classObj, std::wstring key);
void UnlistClassName(int32_t index);
bool GoneFromSlot(void* held, bool unreachable, void* obj);
Tenant LiveTenant(void* liveCls, void* cls);
void NotifyClassAppeared(void* cls, void* firstObj);
void NotifyClassGone(void* cls);
void NotifyClassUnlisted(void* cls, uint64_t listingId);

// The read of one log position the announce and the replay make: ClassLogAt in the drain, a fake in the boot check.
using LogLookup = void* (*)(size_t position, bool* loaded);
void AnnounceLoaded(LogLookup lookup);
void ReplayLoadedTo(const Listener& l, LogLookup lookup);

}  // namespace ue_wrap::object_index::detail
