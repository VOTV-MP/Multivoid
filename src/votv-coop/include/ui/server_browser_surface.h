// ui/server_browser_surface.h -- the one door that opens the server browser.
//
// The browser is the native UMG screen (`ui/server_browser_native`), built into the game's own menu switcher. The door exists
// because it has five callers: the Join a game button, and four recovery paths in `harness/session_runtime.cpp` that reopen the
// browser after a join or host fails. Every one of them goes through Open(), which is also where the update check is asked for.

#pragma once

namespace ui::server_browser_surface {

// Open the browser, and ask for the update check and the thanks list: opening it is a request to talk to the master.
void Open();

// True while the browser is showing. The question every caller has is "is a browser up": asking it keeps a second click on
// Join a game from re-issuing Open() on an already-visible screen.
bool IsOpen();

// Driven from the main-menu tick after the browser's own. The dev autoopen (`browser_autoopen`) lives here, since it opens the
// way the button does; a no-op with the row off.
void OnMenuTick();

}  // namespace ui::server_browser_surface
