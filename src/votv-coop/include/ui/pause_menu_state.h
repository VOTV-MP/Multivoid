// ui/pause_menu_state.h -- whether VOTV's native pause/ESC menu is up.
//
// A leaf: it includes nothing of ours, so every surface that must yield to the pause menu (the native dialogs, the
// overlay, the nameplates) can ask without reaching up into ui/multiplayer_menu, which owns the Tick observer that
// writes the stamp.
#pragma once

namespace ui::pause_menu_state {

// The pause menu's Tick observer calls this on every pause-menu tick. Game thread.
void NotePauseMenuTick();

// True while VOTV's native pause/ESC menu (ui_menu_C with isPause) is currently up. Backed by a freshness-stamped atomic
// the game-thread Tick observer updates, so this is RENDER-THREAD / WndProc safe. What must not stand over that menu reads
// it: the chat's lines and the chat key, the nameplates, the network stats, the overlay's HUD pass. Auto-clears ~250 ms
// after the pause menu stops ticking (closed or back in gameplay).
bool IsPauseMenuOpen();

}  // namespace ui::pause_menu_state
