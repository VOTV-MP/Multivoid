// coop/dev/host_window_drill.h -- [dev] the proof of the hosting window: that a save row can be chosen by a click, that the
// window shows what the chosen save stores, and that it can be left.

#pragma once

// Run solo at the main menu (no session), native browser on, with a save on disk that stores a screenshot. The drill opens the
// browser the way the MULTIPLAYER button does and the hosting window the way the browser's Host button does, then presses as
// a player does, without touching the OS cursor: the clicks are posted window messages (coop/dev/posted_click, ui/native_pointer
// holding the pointer for them), and the screens' own hit tests decide.
//   green   reads the listed saves for the first that stores a screenshot, scrolls its row into view with the list's own
//           scroll call and clicks it; judges that it was chosen, and, once the window has answered its screenshot request,
//           that the preview image holds a texture of the size the screenshot's header names; clicks a backup row of that
//           save, when it has one, and judges that Next would host it; presses Next (step two opens, nothing is hosted) and
//           Back out of it, then Back on the window, and judges that the window closed. No save with a screenshot: INVALID.
//   red_row_shift   the same, with the click aimed one row above the picked row: another row or New game is chosen, and the
//           drill must say FAIL.
//   red_preview   the same, with the window dropping the screenshot's bytes instead of importing them: the preview image
//           holds no texture, and the drill must say FAIL.

namespace coop::dev::host_window_drill {

// At the browser, at the hosting window with the save chosen and at step two, the game window is captured by the mod's own
// capture (harness/screenshot) as coop-screenshots/host_window_<screen>.png, a fixed name per screen.
//
// The line is `rig: VERDICT host-window PASS|FAIL|INVALID`. A FAIL is said the moment it is known and runs no later leg; every
// wait ends INVALID, naming it, past a bound, and a bound never says anything else. A rig with no save on disk is INVALID.

// What a red arm switches off, at its site in ui/host_window_details: PreviewImport drops the screenshot's bytes where the
// window would import them, so the window answers its request with no texture and the drill's preview leg must FAIL.
// Latched on first call; false in every other arm and with the row off.
enum class Fix { PreviewImport };
bool Disabled(Fix fix);

// Once per native-browser menu tick. `menu` is the ui_menu_C, `browserShown` whether the browser says it is open. A no-op
// with the row off or once the verdict is said. Game thread.
void Tick(void* menu, bool browserShown);

// The menu instance the run was on is gone: a run holding the pointer says INVALID and gives the pointer back, since no tick
// will come to do it. Game thread.
void OnMenuGone();

}  // namespace coop::dev::host_window_drill
