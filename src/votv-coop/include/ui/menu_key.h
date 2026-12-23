// ui/menu_key.h -- F1, Multivoid's menu key: in a world it opens and closes the Tools window (ui/host_tools), in the bare
// main menu it opens and closes the server browser. The window procedure takes the key and posts the decision to the
// game thread.

#pragma once

#include <cstdint>

namespace ui::menu_key {

// A message of the game's window, on the window procedure's thread. Takes F1's key-down while the Tools window is up, or
// while F1 may be taken from the game; an auto-repeat is taken and does nothing. True: the message is taken.
bool OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

// What one press of F1 does where the player stands, said in one log line. Game thread.
void Judge();

}  // namespace ui::menu_key
