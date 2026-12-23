// coop/dev/native_dialog_drill.h -- [dev] the proof of the native dialog kit (ui/native_dialog over ui/native_surface).
// One peer launched to the main menu, row native_dialog_drill. The drill's thread, spawned with the menu drills, judges:
//   menu    the end-of-session and install-problem dialogs and a two-button sample, each answered by a posted click, Escape and
//           Enter: it closes, the right handler runs once, and the modal surfaces held fall back to what they were.
//   world   the save loads; the end-of-session dialog over the world takes the input (the cursor is shown) and returns it.
//   offer   the content offer, at the menu and over the world, armed with a token the policy refuses (nothing is applied):
//           Enter answers nothing; a click on the Pictures check unticks it; Download posts Pictures=No; Escape posts Not now;
//           a press over Download's hidden half, a walked click soon after the offer appeared, and a press in place on
//           a rebuilt (Merge) Download answer nothing, each with a control (protection off, appearance window 0) that MUST answer, else INVALID. A click on a button first waits until the
//           dialog takes clicks (ui/native_dialog TakesClicks): a state, not a sleep.
//   reopen  offer::Reopen after a Yes and after a No: the left button reads Back, the tick says it, and Escape keeps it.
//   travel  a sample dialog open when the game travels back to the menu is taken down, unpinned, and told it was dropped.
// The line is `rig: VERDICT native_dialog PASS|FAIL|INVALID`; a FAIL is said at the first check that fails, and every wait ends
// INVALID, naming it, past a bound. One picture per dialog is written to coop-screenshots/. The row is off|green|red_keys|
// red_release|red_offer_enter|red_reopen_answers; a red arm switches one production site off and fails on its own leg.

#pragma once

#include <windows.h>

#include <cstdint>

namespace coop::dev::native_dialog_drill {

// Which production site a red arm switches off.
enum class Fix { Keys, Release, OfferEnter, ReopenAnswers };

// True when the run's red arm names `fix`. Latched on first call; false in every other arm and with the row off.
bool Disabled(Fix fix);

// The host drill's control of the keyboard give-back (ui/native_surface): with it armed, the last Hide of a Modal skips giving the
// game's menu its keyboard focus, once. Arm returns whether it was armed before, so a caller learns whether the give-back ran.
// Take is the surface's side: true, and disarmed, when the skip is armed. Game thread. Default off.
bool ArmGiveBackSkip(bool on);
bool TakeGiveBackSkip();

// Whether a window the kit builds takes the pointer over a button's hidden half (the protection). True always, except for the
// drill's own control press, which turns it off for one offer to show the press would otherwise answer it.
bool WindowTakesPointer();

// The window in ms a dialog button's click must begin after the dialog appeared (ui/native_dialog): the system's double-click
// time, except inside the drill's own appearance and Merge steps, which set it to show the rule with a window of their choosing
// (0: a click after the appearance always answers; INT32_MIN: no click is ever early, the rule is off).
int32_t ClickWindowMs();

// The drill's thread, spawned by the harness for a menu launch when the row is not off.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::native_dialog_drill
