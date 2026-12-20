// coop/dev/settings_opener_drill.h -- [dev] DOES "OPEN SETTINGS" LAND ON THE ONLINE SERVICES ROW, AND DOES BACK COME HOME?
//
// Run on a CLIENT at the main menu (no net.role, VOTVCOOP_MENU_PROCEED=1, drill_cursor on, browser_autoopen off) with
// net.online_services off; `settings_opener_drill` arms it. Two legs (the browser, then the Join by code window), each on a state:
// it presses Open Settings with posted window messages and waits for the opener to end its open (it moves the OS cursor onto the
// painted row). The row must lie inside the scroll box, and a frame after the move its label must be the hover yellow and the
// description panel must read its description. The drill then moves the cursor onto the row below: a frame later the label must be
// white and the panel must read that row's description. Settings is left by its Back (the browser leg) or by Escape posted to the
// game window (the code window leg), and the screen the leg began on must show again.
// FAIL at once when a handled click opened no Settings, none of the mod's sections, or no row; the row is outside the view; or a
// hover read is wrong. INVALID when a wait passes its bound, or the game window is not in front or the mouse moved after the click
// (the opener leaves the cursor then). `settings_opener_red=no_scroll` leaves the scroll out: the first leg must say FAIL where the
// row is outside the view. `settings_opener_red=no_move` leaves the cursor move out: the first leg must say FAIL where the
// description panel does not read the row's description.
// The verdict line is `rig: VERDICT settings-opener PASS|FAIL|INVALID -- <what>`.

#pragma once

namespace coop::dev::settings_opener_drill {

// Once per pump frame tail (the main menu's own ui_menu_C is read from the gamemode, so the drill ticks while the browser, the
// code window or the settings screen is the page). A latched read unless the row is on, and once the verdict is said. A menu
// that goes under a run in progress says INVALID and gives the pointer back. Game thread.
void OnFrameTail();

}  // namespace coop::dev::settings_opener_drill
