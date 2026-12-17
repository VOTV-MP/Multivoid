// coop/dev/multiplayer_click_drill.h -- [dev] DOES A CLICK ON THE MULTIPLAYER BUTTON OPEN THE SERVER BROWSER?
//
// Run solo at the main menu with the `drill_cursor` row on. Once the button is injected and laid out, the drill walks the
// held pointer onto it (coop/dev/posted_click), posts a press and a release, and waits for the browser to open. It ends
// on `rig: VERDICT multiplayer-click PASS|FAIL|INVALID`: PASS the tick the browser opens, FAIL when the browser is still
// closed one tick after the held pointer reads the posted release as up (the window procedure has processed it), INVALID
// when the pointer never reached the button, or the press or the release never read within 300 ticks, or the browser was
// open before the click. The red arm is the row `multiplayer_click_bind_off`,
// which leaves the button unbound, so the posted click opens nothing and the verdict is FAIL.
// DEV-ONLY: it posts messages into the game window, behind its own config row.

#pragma once

namespace coop::dev::multiplayer_click_drill {

// Called once per main-menu tick with the MULTIPLAYER button (null until it is injected). A no-op unless
// `multiplayer_click_drill=1`, and once the verdict is said. Game thread.
void Tick(void* button);

// True when the red arm asks the button to be left unbound. Latched on first call. Game thread.
bool BindOff();

}  // namespace coop::dev::multiplayer_click_drill
