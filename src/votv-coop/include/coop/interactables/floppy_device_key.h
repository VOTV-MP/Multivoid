// coop/interactables/floppy_device_key.h -- the name the floppy slot lane gives a disc device across peers. A header of
// its own, below every part of the lane: its files share it, and so do the lane's [dev] hooks and the disc race drill.

#pragma once

#include "ue_wrap/devices/floppy_slot.h"

#include <cstdint>

namespace coop::floppy_slot_sync {

// One disc device: its kind, and its id within the kind -- a server box's is coop/interactables/server_farm's, the one
// laptop's is kLaptopId.
struct DeviceKey {
    ue_wrap::floppy_slot::DeviceKind kind;
    uint32_t id;
};
inline constexpr uint32_t kLaptopId = 1;

inline bool operator==(const DeviceKey& a, const DeviceKey& b) { return a.kind == b.kind && a.id == b.id; }
inline bool operator!=(const DeviceKey& a, const DeviceKey& b) { return !(a == b); }
inline bool operator<(const DeviceKey& a, const DeviceKey& b) { return a.kind != b.kind ? a.kind < b.kind : a.id < b.id; }

}  // namespace coop::floppy_slot_sync
