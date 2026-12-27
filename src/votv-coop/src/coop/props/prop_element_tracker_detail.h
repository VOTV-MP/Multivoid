// coop/props/prop_element_tracker_detail.h -- INTERNAL shared state between
// prop_element_tracker.cpp (Mark/Unmark maintenance + reaper),
// prop_census.cpp (the seed/re-seed GUObjectArray walk) and prop_tracked_keys.cpp
// (the key -> live-actor index family).
//
// Sibling-internal header (the coop/net/session_lanes.h / event_dispatch.h
// precedent) -- NOT part of the public coop/ include surface; only the three
// TUs above include it.
//
// The maintained set semantics are the tracker's (see the H2-redux comment
// there): seeded once by the census walk, then maintained by Init POST
// (insert) + K2_DestroyActor PRE (evict). Mutex held only for brief set ops;
// no engine calls under lock.

#pragma once

#include "ue_wrap/core/slot_id.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace coop::prop_element_tracker {

extern std::mutex g_knownKeyedPropsMutex;
// Each known actor with the SlotId it was marked under: the address alone is the next prop's too.
extern std::unordered_map<void*, ue_wrap::reflection::SlotId> g_knownKeyedProps;
inline constexpr size_t kKnownKeyedPropsCap = 16384;
// [dev] slot_reuse_drill's red: the marks are read by the address alone. Game thread; false outside the drill's own call.
extern bool g_marksAlone;

// Marks `actor` known under `slot`, with g_knownKeyedPropsMutex held. True when it is new: the address was absent, or held
// another object's SlotId. The cap refuses only a new address.
inline bool NoteKnownKeyed(void* actor, ue_wrap::reflection::SlotId slot) {
    const auto it = g_knownKeyedProps.find(actor);
    if (it != g_knownKeyedProps.end()) {
        if (g_marksAlone || it->second == slot) return false;
        it->second = slot;
        return true;
    }
    if (g_knownKeyedProps.size() >= kKnownKeyedPropsCap) return false;
    g_knownKeyedProps.emplace(actor, slot);
    return true;
}

// Key-map private helpers (defined in prop_tracked_keys.cpp, which solely owns
// the g_keyToActor / g_actorToKey maps + their leaf mutex). The tracker's
// MarkPropElement / UnmarkKnownKeyedProp / ReapDeadLocalPropElements call these
// two; every other index access goes through the public header's lookups.
// Caller must hold NO other mutex (the tracked-keys mutex is a LEAF).
void TrackKeyForActor_(void* actor, const std::wstring& key, ue_wrap::reflection::SlotId slot);
// By address, for the destroy seam; with a SlotId only that object's entry, for a dead one's address.
void EraseTrackedKeyForActor_(void* actor);
void EraseTrackedKeyForActor_(void* actor, ue_wrap::reflection::SlotId slot);

}  // namespace coop::prop_element_tracker
