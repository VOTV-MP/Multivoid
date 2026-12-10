// coop/world/spill_decal_class.h -- the decal classes the spill lane receives, and the loading of one this process has
// not met. See coop/world/spill_sync.h.
//
// A word of another peer names a decal class; the wire only selects a row of a fixed table (each row the class's own
// /Game path), never a path it names. The table is an allow-list: a name outside it is never resolved, whatever this
// process has loaded. A class the process has not loaded (a poo's splat on a machine that has met no poo) is loaded once
// from its row and pinned.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::spill_sync {

// Whether `name` is a row of the table (compared without case). Reads only.
bool IsLaneClass(const std::wstring& name);

// The class `name` names as this process holds it, else the one its table row loads now. Null for a name outside the table,
// for a load that found nothing (not tried again), for a class loaded but not yet visible in the object index (asked of the
// index again at the next word, never loaded or pinned twice), and on the red arm (spill_class_load_off). Game thread.
void* DecalClassOf(const std::wstring& name);

// DEV-DRILL ONLY: the table's rows, and whether this process holds the class of a row now (asked of the object index after a drain,
// loading nothing). The class-load leg takes the first row a process has not met. Game thread.
size_t DecalClassCount();
const wchar_t* DecalClassName(size_t row);
bool DecalClassLoadedHere(const wchar_t* name);

// How many classes this process had not met and the table loaded.
uint32_t ClassesLoaded();

}  // namespace coop::spill_sync
