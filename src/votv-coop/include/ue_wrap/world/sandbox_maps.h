// ue_wrap/world/sandbox_maps.h -- the maps a Sandbox world can be made on, as the game lists them.
//
// The game's own list is lib_getFunc_C::getSandboxMaps, a constant array in the order its slot menu shows. That menu's combo
// (cbox_sboxLevel) is filled from it (makeSboxMaps, ui_saveSlots.cpp:2040-2077) and then gets three achievement-gated
// entries added (ui_saveSlots.cpp:145, :624-631): two are names the list already holds, and the third (untitled_202) is one
// the new-game path refuses, since it accepts only a map this list names (ui_saveSlots.cpp:377-381). So the list a window
// offers is exactly this function's answer, which is the set the game itself lets a new Sandbox world open on. Engine read
// only: no gameplay or co-op state. Game thread.

#pragma once

#include <string>
#include <vector>

namespace ue_wrap::sandbox_maps {

// The game's list, called now and kept by no one, in the game's order: the first entry is the game's default pick
// (ui_saveSlots.cpp:1198-1204). False, with `out` empty, when the function cannot be called or answers nothing.
bool Read(std::vector<std::wstring>& out);

}  // namespace ue_wrap::sandbox_maps
