// coop/dev/host_window_rules_judge.h -- [dev] what the host-window drill's rules arms judge once the rules are written:
// that the write into an existing save's file changed that file's rules and nothing else, and that the world which came up
// from it runs under the rules the window set. The drill (coop/dev/host_window_drill) clicks; this judges and cleans up.
//
// The file: before Host is pressed the judge keeps the save's own rules and every top-level property of its .sav
// (ue_wrap/engine/gvas_meta, name and raw bytes); the writer (ue_wrap/engine/save_browser) tells it, on the game thread right
// after SaveGameToSlot, and it reads the file again: any top-level property but `localGameRules` that differs is a FAIL that
// names it. The world: at `rig: READY hosting` it reads the live rules (the process copy, the saved copy), the difficulty
// byte of the process copy and the one the gamemode latched on its BeginPlay, which are read only once, so only a rules write
// that landed before the load can make them agree. A FAIL is said at once, and the save is put back first: the existing
// save's original rules written back with the same writer, or the new game's slot deleted. Game thread.

#pragma once

#include "coop/session/rig_verdict.h"

#include <string>

namespace coop::dev::host_window_rules_judge {

// What the drill set in the window.
struct Run {
    bool         existing = true;     // an existing save (else a new game, whose slot the writer reports)
    bool         redField = false;    // the writer also moves one non-rule field of the save, so the file check must FAIL
    std::wstring slot;                // the save Next hosts (existing)
    std::string  boolKey;             // the bool rule flipped
    bool         boolSet = false;     // its value after the click
    int          diffSet = -1;        // the difficulty ordinal after the click (existing only; -1 none)
};

// The verdict is said by the drill, which owns the tag and the end of the run: the judge hands it the outcome.
using ConcludeFn = void (*)(coop::rig_verdict::Outcome outcome, const char* said);

// Before Host: reads what the judge compares against and arms the writer's probe. False when that could not be read: the
// drill then says INVALID, with `why` filled.
bool Arm(const Run& run, ConcludeFn conclude, std::string& why);

// Puts the save back (or deletes the new game's slot) when a run armed ends any way other than through the judge: the
// drill calls it before it says any verdict, INVALID and the time bound included. A no-op (true) when nothing is armed.
// False when the restore was refused: `refusedNote` then holds what the verdict line must add, and the outcome must be
// INVALID, never PASS.
bool RestoreIfArmed(std::string& refusedNote);

// `rig: READY hosting` reached: judges the live rules, cleans up and concludes. A no-op unless armed.
void OnHosting();

}  // namespace coop::dev::host_window_rules_judge
