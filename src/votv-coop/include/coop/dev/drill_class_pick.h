// coop/dev/drill_class_pick.h -- [dev] the prop classes of the game's catalog this process has not loaded, for a drill that
// causes the load itself (class_ready_drill, hand_record_drill=park).

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace coop::dev::drill_class_pick {

// The Blueprint classes under /Game/objects/ whose asset name starts with "prop_" that the object index does not list, up to
// `max`, in the registry's order. `*registrySize` is how many prop classes the registry holds (0: it gave none). The index
// is drained first by the caller (object_index::DrainAll), so "not listed" means "not loaded". Game thread.
std::vector<std::wstring> UnloadedPropClasses(size_t max, size_t* registrySize);

}  // namespace coop::dev::drill_class_pick
