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
#include <unordered_set>

namespace coop::prop_element_tracker {

extern std::mutex g_knownKeyedPropsMutex;
extern std::unordered_set<void*> g_knownKeyedProps;
inline constexpr size_t kKnownKeyedPropsCap = 16384;

// Key-map private helpers (defined in prop_tracked_keys.cpp, which solely owns
// the g_keyToActor / g_actorToKey maps + their leaf mutex). The tracker's
// MarkPropElement / UnmarkKnownKeyedProp / ReapDeadLocalPropElements call these
// two; every other index access goes through the public header's lookups.
// Caller must hold NO other mutex (the tracked-keys mutex is a LEAF).
void TrackKeyForActor_(void* actor, const std::wstring& key, ue_wrap::reflection::SlotId internalIdx);
void EraseTrackedKeyForActor_(void* actor);

}  // namespace coop::prop_element_tracker
