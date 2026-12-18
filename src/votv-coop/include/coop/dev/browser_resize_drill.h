// coop/dev/browser_resize_drill.h -- [dev] the proof of the server browser's corner grip: that a press on it and a drag of the
// pointer resize the window, that the size is remembered, and that it stops at the least size.

#pragma once

// Run solo at the main menu (no session), native browser on. The drill opens the browser the way the MULTIPLAYER button does and
// drags the grip as a player does, without touching the OS cursor: the press, the moves and the release are posted window
// messages (coop/dev/posted_click, ui/native_pointer holding the pointer for them), and the screen's own hit test decides. The
// window is judged in the browser's own units against the pointer's travel as the screens' own conversion reads it, twice the
// travel since the window stays centred, and against the rows browser.width and browser.height.
//   green          drags the grip by half the room the window has to grow, on each axis, and judges that the window grew by
//                  twice the travel and that the rows hold the size; closes and reopens the browser and judges the size that
//                  came back; drags the grip back past the least size and judges that the window stops at 980 by 662 and the
//                  rows hold it.
//   red_released   the same first leg with the button let go right after the press: the pointer walks and the window must not
//                  follow, and the drill must say FAIL.
// The rows are put back at the end.

// The line is `rig: VERDICT browser-resize PASS|FAIL|INVALID`. A FAIL is said the moment it is known and runs no later leg; every
// wait ends INVALID, naming it, past a bound, and a bound never says anything else. A window with under 60 units to grow on both
// axes is INVALID, and so is a run without drill_cursor=1 (the grip's press and release need Slate to see the held pointer).

namespace coop::dev::browser_resize_drill {

// Once per native-browser menu tick. `menu` is the ui_menu_C, `browserShown` whether the browser says it is open. A no-op with the
// row off or once the verdict is said. Game thread.
void Tick(void* menu, bool browserShown);

// The menu instance the run was on is gone: a run holding the pointer says INVALID and gives the pointer back, since no tick will
// come to do it. Game thread.
void OnMenuGone();

}  // namespace coop::dev::browser_resize_drill
