// ue_wrap/world/halloween.h -- the count of Halloween pumpkins (halloweenMaster_C).
//
// The gamemode holds one halloweenMaster. A pumpkin's use runs its `addPumpkin`: the count by one, then under thirteen a
// hint and a laugh, and from thirteen the horde's controller, a howl and an achievement. A spooky pumpkin writes the count
// itself and calls its `check`. Game thread.

#pragma once

#include <cstdint>

namespace ue_wrap::halloween {

// The gamemode's halloweenMaster, or null in a world without one.
void* Master();

// Its `pumpkins`. False when it cannot be read or written.
bool ReadCount(void* master, int32_t& out);
bool WriteCount(void* master, int32_t count);

// Runs its `addPumpkin`. False when the call did not run.
bool AddPumpkin(void* master);

// Runs its `check`, which follows a count a spooky pumpkin wrote itself. False when the call did not run.
bool Check(void* master);

}  // namespace ue_wrap::halloween
