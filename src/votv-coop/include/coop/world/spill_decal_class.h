// coop/world/spill_decal_class.h -- the decal classes the spill lane receives, and the loading of one this process has
// not met. See coop/world/spill_sync.h.
//
// A word of another peer names a decal class; the wire only selects a row of a fixed table (each row the class's own
// /Game path), never a path it names. A class the process has not loaded (a poo's splat on a machine that has met no
// poo) is loaded once from its row and pinned; a name outside the table is not resolved.

#pragma once

#include <cstdint>
#include <string>

namespace coop::spill_sync {

// The class `name` names as this process holds it, else the one its table row loads now (once: a load that found
// nothing is not tried again). Null for a name outside the table, a load that found nothing, or the red arm
// (spill_class_load_off). Game thread.
void* DecalClassOf(const std::wstring& name);

// How many classes this process had not met and the table loaded.
uint32_t ClassesLoaded();

}  // namespace coop::spill_sync
