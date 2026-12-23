// ui/menu_key.h -- Multivoid's two menu keys (ui/mod_keys), both F1 unless the player gave others: in a gameplay world
// the cheat menu's opens and closes the Tools window (ui/host_tools), in the bare main menu the server list's opens and
// closes the server browser; each key is the game's in the other place. The window procedure asks what a press would do,
// takes it only when it would act, and posts the act to the game thread. In a gameplay world with net.cheats off, or with
// nothing of this player's in the Tools window, a press is the game's.

#pragma once

#include <cstdint>

namespace ui::menu_key {

// The press's answers a drill judges.
inline constexpr const char* kAnswerDialog = "nothing: a dialog or window of the mod, or a join's cover, is up";
inline constexpr const char* kAnswerPause = "nothing: the pause menu is open";
inline constexpr const char* kAnswerCheatsOff = "nothing: cheats are off, so the key is the game's in a world";
inline constexpr const char* kAnswerNoContent = "nothing: the Tools window holds nothing for this player";

// A fresh press of a menu key, `vk`, on the window procedure's thread (ui/window_filter). It is taken only when it will
// act: when it is the key that listens where the player stands, it is not being typed, and a press would do something (not
// with a dialog, the pause menu or a menu page other than the bare main menu up, not in a world with net.cheats off, with
// another function of the mod on the key or with a Tools window that holds nothing for this player). Otherwise it goes on
// to the game, so the game's Binds screen can be given the key. `ignoreForeground`: a drill's posted key reaches an
// unfocused window. True: the press is taken.
bool OnPress(unsigned vk, bool ignoreForeground);

// Does what one press of the menu key does where the player stands, said in one log line. Game thread.
void Judge();

// [dev] For the drill: the presses answered so far and the last answer. Game thread.
int DevPresses();
const char* DevAnswer();
// [dev] The drill's red: a press goes on past a dialog, a window or a join's cover. Game thread.
void DevSkipDialog(bool on);
// [dev] The keys drill's red: a press is taken where it does nothing, so it never reaches the game. Game thread.
void DevTakeAlways(bool on);

}  // namespace ui::menu_key
