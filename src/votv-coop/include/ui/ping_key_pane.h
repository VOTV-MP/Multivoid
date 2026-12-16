// ui/ping_key_pane.h -- the F1 menu's Interface > Ping page: the key that pings (coop/comms/ping), bound by pressing
// it. Its button arms a capture, and the overlay's window procedure hands the next press to HandleCapture while the
// menu is open: Alt (the tap of Alt alone), any other key, or the middle or a side mouse button. Esc cancels; F1
// cancels and closes the menu as it always does. The key is judged on the game thread against Multivoid's own keys
// (ui/overlay_hotkeys) and the game's (coop/input/game_key_use), as an event bind is: a key either holds is refused,
// with a note on the page; any other is set on the ping.key row, which saves it and takes effect at once.

#pragma once

#include <cstdint>

namespace ui::ping_key_pane {

// The page. Render thread.
void Render();

// The window procedure's look at a message while a capture is armed: true when the press is taken (not passed on).
// The window procedure's thread.
bool HandleCapture(unsigned msg, uintptr_t wParam, intptr_t lParam);

// Arm a capture, as the page's button does (the key drill presses it this way), or drop one: the menu closing, the
// window losing focus. Any thread.
void BeginCapture();
void CancelCapture();

// For the key drill: keys the capture set on the row, and keys it refused. Any thread.
struct Stats {
    uint32_t taken = 0;
    uint32_t refused = 0;
};
Stats ReadStats();

}  // namespace ui::ping_key_pane
