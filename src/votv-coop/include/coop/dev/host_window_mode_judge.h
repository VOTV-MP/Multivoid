// coop/dev/host_window_mode_judge.h -- [dev] what the host-window drill's mode arms judge: that the world a new game was
// hosted in runs under the game mode the window was set to. The drill (coop/dev/host_window_drill) sets the window and
// presses; this judges at `rig: READY hosting` and owns the new world's slot, which it deletes at every way out.
//
// The new world carries one fixed name (kWorldName), typed into the window's field by the drill, so its slot is known
// before it exists: the prefix is the game's own per-mode one, and the slot is deleted under every mode's prefix, since
// a run that failed may have made it under another mode than the one it asked for. Game thread.

#pragma once

#include "coop/session/rig_verdict.h"

#include <string>

namespace coop::dev::host_window_mode_judge {

// The name the drill gives its new world.
inline constexpr const char* kWorldName = "zcoop_mode_drill";

// The verdict is said by the drill, which owns the tag and the end of the run: the judge hands it the outcome.
using ConcludeFn = void (*)(coop::rig_verdict::Outcome outcome, const char* said);

// Before Host: remembers the mode the window was set to and, for a Sandbox world, the map it was given (empty: not judged), and
// deletes a slot of the drill's name that an earlier run left
// (a new game of a taken name is refused, which would end this run for a reason that is not the one under test).
void Arm(int mode, const std::string& map, ConcludeFn conclude);

// `rig: READY hosting` reached: reads the mode the live world runs under, and the map it opened on when one was given, and
// concludes. A no-op unless armed.
void OnHosting();

// Deletes the drill's slot under every mode's prefix. The drill calls it before it says any verdict.
void DeleteDrillSlots();

// The same moment with the host_window_drill_keep_slot row on: the slot of the world hosted under `mode` stays on disk
// and is named in one log line, once per run; a mode that was never chosen, or whose slot does not exist, keeps nothing
// and says nothing.
void KeepDrillSlot(int mode);

}  // namespace coop::dev::host_window_mode_judge
