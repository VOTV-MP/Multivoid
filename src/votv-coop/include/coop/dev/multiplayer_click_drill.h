// coop/dev/multiplayer_click_drill.h -- [dev] DOES A CLICK ON THE JOIN A GAME BUTTON OPEN THE SERVER BROWSER, AND DO ITS
// BACK AND ACTION BAR TAKE THEIR OWN CLICKS?
//
// Run solo at the main menu with the `drill_cursor` row on. The drill walks the held pointer onto the injected button
// (coop/dev/posted_click), posts a press and a release, and ends on `rig: VERDICT multiplayer-click PASS|FAIL|INVALID`.
// Arm `open` stops at the browser opening. Arm `actions` goes on: it clicks Update list and judges the outcome its handler
// records, then clicks Back and judges that the browser closes. FAIL is said the moment a click has been handled
// (posted_click::ClickHandled) with its effect missing; INVALID when the pointer never reached a target, a press or release
// never read within 300 ticks, or the browser was not in the state the click needs. Red arms: `multiplayer_click_bind_off`
// (the first click) and `browser_actions_bind_off` (Back and the action bar, so Update list asks for no refresh).
// DEV-ONLY: it posts messages into the game window, behind its own config row.

#pragma once

namespace coop::dev::multiplayer_click_drill {

// Called once per main-menu tick with the Join a game button (null until it is injected). A no-op with the row off, and once
// the verdict is said. Game thread.
void Tick(void* button);

// True when the red arm asks the Join a game button to be left unbound. Latched on first call. Game thread.
bool BindOff();

// True when the red arm asks the server browser's Back and action bar to be built without catching their clicks. Latched on
// first call. Game thread.
bool ActionsBindOff();

}  // namespace coop::dev::multiplayer_click_drill
