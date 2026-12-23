// ue_wrap/actors/toolgun.h -- which tools a toolgun's next press runs, read from the gun and its menu, and the pick a
// dev drill writes there. Engine access only (principle 7). Game thread.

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

// Picks `toolClass` as the tool the next press spawns, and `spawnName` (a list_props row) as what the spawn tool
// spawns, in the gun's menu. False when a member does not read or the gun has no menu yet (it takes one as it is
// held).
bool WritePick(void* toolgun, void* toolClass, const wchar_t* spawnName);

}  // namespace ue_wrap::toolgun
