// coop/dev/data_place_drill.h -- [dev] the drill of the folder of the player's files (ui/mod_settings' rows,
// ui/data_place_window, _found and _dialogs), by posted clicks. Verdict 'rig: VERDICT data-place PASS|FAIL|INVALID'.
// One launch at the main menu:
//   choose    the rows, the window's choices, typed paths and their refusals, an order and its cancel for both sorts, Escape
//   found     a folder that holds files: Cancel orders nothing, "Use these" orders
//   pictures  the rows, the window and that dialog in English, Russian and Chinese, each said as `rig: SHOT <name>`
// Launches of one run, whose driver makes the record file (VOTVCOOP_PLACES_FILE) and the folder (VOTVCOOP_PLACE_SCRATCH):
//   move, moved       the order, then the start that moved the files
//   lost, lost_world  the folder is away: the dialog and a host's refusal; the same start booted as a host
//   back              the folder is back: as after moved, with no dialog
// Without VOTVCOOP_PLACES_FILE it says INVALID and orders nothing, so the person's own record is never written; it never
// orders "Beside the game's saves", which is the person's own folder.

#pragma once

#include <windows.h>

namespace coop::dev::data_place_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::data_place_drill
