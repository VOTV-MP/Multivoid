// ue_wrap/actors/toolgun.h -- which tools a toolgun's next press runs, read from the gun and its menu. Engine reads
// only (principle 7). Game thread.

#pragma once

namespace ue_wrap::toolgun {

// The classes a press of a prop_toolgun_C runs code of (prop_toolgun.cpp, toolgunuse). `picked` is the one it spawns
// and inits: the class in the menu's toolData, the gun's `spawnmenu` (prop_toolgun.cpp:179); null when none is picked.
// `pending` is the class of a tool already spawned and waiting for this press's commit, the gun's `toolObject`; null
// when none waits.
struct PressTools {
    void* picked = nullptr;
    void* pending = nullptr;
};

// False, with `out` untouched, when a member of the gun or of its menu does not read.
bool ReadPressTools(void* toolgun, PressTools& out);

}  // namespace ue_wrap::toolgun
