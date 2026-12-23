// ui/menu_key.h -- Multivoid's menu key (F1 unless the player gave another, ui/mod_keys): in a world it opens and
// closes the Tools window (ui/host_tools), in the bare main menu it opens and closes the server browser. The window
// procedure takes the press and posts the decision to the game thread.

#pragma once

#include <cstdint>

namespace ui::menu_key {

// Two of a press's answers, the ones a drill judges.
inline constexpr const char* kAnswerDialog = "nothing: a dialog or window of the mod, or a join's cover, is up";
inline constexpr const char* kAnswerPause = "nothing: the pause menu is open";

// A fresh press of the menu key, `vk`, on the window procedure's thread (ui/window_filter). Takes it while the Tools window
// is up, or while the key may be taken from the game (`ignoreForeground`: a drill's posted key reaches an unfocused window).
// True: the press is taken.
bool OnPress(unsigned vk, bool ignoreForeground);

// What one press of the menu key does where the player stands, said in one log line. Game thread.
void Judge();

// [dev] For the drill: the presses answered so far and the last answer. Game thread.
int DevPresses();
const char* DevAnswer();
// [dev] The drill's red: a press goes on past a dialog, a window or a join's cover. Game thread.
void DevSkipDialog(bool on);

}  // namespace ui::menu_key
