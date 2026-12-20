// coop/dev/native_dialog_drill.h -- [dev] the proof of the native dialog kit (ui/native_dialog over ui/native_surface).
//
// One peer launched to the main menu, row native_dialog_drill. The drill's thread, spawned with the menu drills, judges:
//   menu    the end-of-session dialog and the install-problem dialog (opened through their owners) and a two-button sample,
//           each answered by a posted click on its button and by Escape and Enter through the window: it closes, the right
//           handler runs once, and the surfaces held fall back to what they were before.
//   world   the save loads; the end-of-session dialog opened over the world takes the input (the cursor is shown) and gives
//           it back on its answer.
//   offer   the custom-content offer, at the menu and over the world, armed with a token the policy refuses: Enter answers
//           nothing, a click unticks its Pictures check, Download posts Pictures=No, Escape posts Not now.
//   travel  a sample dialog open when the game travels back to the menu is taken down, unpinned, and told it was dropped.
// The line is `rig: VERDICT native_dialog PASS|FAIL|INVALID`; a FAIL is said at the first check that fails, and every wait ends
// INVALID, naming it, past a bound. One picture per dialog is written to coop-screenshots/. The row is
// off|green|red_keys|red_release|red_offer_enter; a red arm switches one production site off and fails on its own leg.

#pragma once

#include <windows.h>

namespace coop::dev::native_dialog_drill {

// Which production site a red arm switches off.
enum class Fix { Keys, Release, OfferEnter, HiddenHalf };

// True when the run's red arm names `fix`. Latched on first call; false in every other arm and with the row off.
bool Disabled(Fix fix);

// The drill's thread, spawned by the harness for a menu launch when the row is not off.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::native_dialog_drill
