// ui/menu_key.h -- F1, Multivoid's menu key: in a world it opens and closes the Tools window (ui/host_tools), in the bare
// main menu it opens and closes the server browser. The window procedure takes the key and posts the decision to the
// game thread.

#pragma once

#include <cstdint>

namespace ui::menu_key {

// Two of a press's answers, the ones a drill judges.
inline constexpr const char* kAnswerDialog = "nothing: a dialog or window of the mod, or a join's cover, is up";
inline constexpr const char* kAnswerPause = "nothing: the pause menu is open";

// A message of the game's window, on the window procedure's thread. Takes F1's key-down while the Tools window is up, or
// while F1 may be taken from the game (`ignoreForeground`: a drill's posted key reaches an unfocused window); an
// auto-repeat is taken and does nothing. True: the message is taken.
bool OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam, bool ignoreForeground);

// What one press of F1 does where the player stands, said in one log line. Game thread.
void Judge();

// [dev] For the drill: the presses answered so far and the last answer. Game thread.
int DevPresses();
const char* DevAnswer();
// [dev] The drill's red: a press goes on past a dialog, a window or a join's cover. Game thread.
void DevSkipDialog(bool on);

}  // namespace ui::menu_key
