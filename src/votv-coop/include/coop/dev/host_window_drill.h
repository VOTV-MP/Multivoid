// coop/dev/host_window_drill.h -- [dev] the proof of the hosting window: that a save row can be chosen by a click, that the
// window shows what the chosen save stores, that it can be left, and that the rules it sets reach the world it hosts.

#pragma once

// Run solo at the main menu (no session), native browser on, with a save on disk that stores a screenshot. The drill opens the
// browser the way the MULTIPLAYER button does and the hosting window the way the browser's Host button does, then presses as
// a player does, without touching the OS cursor: the clicks are posted window messages (coop/dev/posted_click, ui/native_pointer
// holding the pointer for them), and Slate, reading that pointer through the drill cursor (run with drill_cursor=1, else
// INVALID), raises the controls' own click events. A click that has been handled with its effect missing says FAIL at once
// (posted_click::ClickHandled); host_window_bind_off, the red arm, leaves the window's controls unbound.
//   green   reads the listed saves for the first that stores a screenshot, scrolls its row into view with the list's own scroll-to (one jump, as a hand's)
//           and clicks it; judges that it was chosen, and, once the window has answered its screenshot request,
//           that the preview image holds a texture of the size the screenshot's header names; clicks a backup row of that
//           save, when it has one, and judges that Next would host it; presses Next (step two opens, nothing is hosted) and
//           Back out of it, then Back on the window, and judges that the window closed. No save with a screenshot: INVALID.
//   red_row_shift   the same, with the click aimed one row above the picked row: another row or New game is chosen, and the
//           drill must say FAIL.
//   red_preview   the same, with the window dropping the screenshot's bytes instead of importing them: the preview image
//           holds no texture, and the drill must say FAIL.
//   rules_existing, rules_new, red_rules_write_off, red_rules_field   set a world's rules in the World rules tab and host it
//           (coop/dev/host_window_rules_judge reads the save file and the live world back); their line is `host-window-rules`.

namespace coop::dev::host_window_drill {

// At the browser, at the hosting window with the save chosen and at step two, the game window is captured by the mod's own
// capture (harness/screenshot) as coop-screenshots/host_window_<screen>.png, a fixed name per screen.
//
// The line is `rig: VERDICT host-window PASS|FAIL|INVALID` (`host-window-rules` for the rules arms). A FAIL is said the moment it
// is known and runs no later leg; every wait ends INVALID, naming it, past a bound, and a bound never says anything else. A rig
// with no save on disk is INVALID.

// What a red arm switches off, at its site: PreviewImport (ui/host_window_details) drops the screenshot's bytes where the
// window would import them, so the window answers its request with no texture and the drill's preview leg must FAIL;
// RulesWrite (harness/world_boot) skips the write of the chosen rules into the save's file, so the world loads under the file's
// own rules and the drill's rules leg must FAIL; ModeStory (ui/host_window_newgame) makes Next hand on Story whatever mode
// was chosen, so the world runs under another mode than the click set and the drill's mode leg must FAIL. Latched on first
// call; false in every other arm and with the row off. MapWrite (harness/world_boot) leaves the Sandbox map out of the new
// save, so the world opens on the class default's level and the drill's level leg must FAIL.
enum class Fix { PreviewImport, RulesWrite, ModeStory, MapWrite };
bool Disabled(Fix fix);

// The mode arms (mode_boot_<n> for n = 1, 4, 5, 6, 7, mode_click, red_mode_story, red_mode_map_off; their line is
// `host-window-mode`) host a new world on New game, with no save row: mode_boot_<n> sets the mode without a click (Sandbox
// with the map host_window_drill_sandbox_map names, flatgrass unless set), mode_click presses the first pill the game offers and lets be chosen that is not Story, and
// both then press Direct, Next, hide and Host. coop/dev/host_window_mode_judge reads the mode the live world runs under at
// `hosting`, and the level it opened on for Sandbox, and deletes the new world's slot at every exit. red_mode_story hands
// Story on and red_mode_map_off leaves the map out of the save; each must FAIL.

// The settings_click arm hosts a New game on the default mode and, on the session settings window (step two), presses the row
// that hides the session from the server browser and then Host, with posted clicks (run with drill_cursor=1). A click that has
// been handled with its effect missing says FAIL at once (posted_click::ClickHandled); `rig: READY hosting` says PASS when the
// session is not listed. Its line is `host-window-mode`. host_settings_bind_off is its red arm.
// True when the red arm asks the session settings window to build its buttons and selector rows without catching their
// clicks and hovers. Latched on first call; false in every other arm and with the row off. Game thread.
bool SettingsBindOff();

// The same for the hosting window's own controls (host_window_bind_off): true when the red arm asks step one's Back and Next,
// world and backup rows, connection cards, mode pills, map row, rules tabs, reset button and rules rows to be built without
// catching their clicks and hovers, so `green` says FAIL at its first handled click. Latched on first call; false in every
// other arm and with the row off. Every arm of this drill needs drill_cursor=1 (its clicks are events). Game thread.
bool BindOff();

// Once per native-browser menu tick. `menu` is the ui_menu_C, `browserShown` whether the browser says it is open. A no-op
// with the row off or once the verdict is said. Game thread.
void Tick(void* menu, bool browserShown);

// The menu instance the run was on is gone: a run holding the pointer says INVALID and gives the pointer back, since no tick
// will come to do it. Game thread.
void OnMenuGone();

// A rig milestone was said (coop/session/rig_ready): the rules arms judge the world at `hosting`, which no menu tick survives
// to see. Thread: the milestone's, the game thread for `hosting`.
void OnMilestone(const char* milestone);

// Once per frame at the pump's tail (the menu's and the world's alike): ends a rules arm whose host never reached `hosting`
// with INVALID once its bound has passed, the save put back. A single enum read when the drill is not waiting. Game thread.
void OnFrameTail();

}  // namespace coop::dev::host_window_drill
