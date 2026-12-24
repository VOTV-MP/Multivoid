// ue_wrap/world/halloween.h -- the Halloween mode's master and its pumpkins (halloweenMaster_C, halloweenPumpkin_C).
// Engine-wrapper layer: reads and one write, no networking. Game thread.

#pragma once

#include <vector>

namespace ue_wrap::halloween {

// Every live pumpkin, one born this frame included: the object index is drained first. For an event, never a tick.
std::vector<void*> Pumpkins();
bool IsPumpkin(void* actor);

// The gamemode's `halloweenMaster`, or null outside the mode.
void* Master();

// The master's `pumpkins`; -1 when it cannot be read. WriteCount is false when it cannot be written.
int Count(void* master);
bool WriteCount(void* master, int count);

}  // namespace ue_wrap::halloween
