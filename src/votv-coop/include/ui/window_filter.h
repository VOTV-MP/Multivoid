// ui/window_filter.h -- what Multivoid does with a message of the game's window before the game sees it: the one filter of
// coop/input/game_window_proc, run on the window procedure's thread. True means the message is consumed. The order:
//   0. the message diagnostics (coop/dev/input_focus_probe), then ui/native_pointer (a drill's posted pointer), the voice
//      keys, the screenshot key (ui/screenshot_key), the chat's lines (a new size) and cameToFront; none of them consumes;
//   1. the key a Bind click waits for (ui/event_binds), ahead of the modal keys, so Escape cancels the catch;
//   2. ui/native_keys: a modal surface takes its keys whole, so one Escape or Enter never also fires something below;
//   3. a key bound to a game event (ui/event_binds), while nothing of ours is up, the pause menu is closed and no text
//      field would type it. The keys Multivoid takes itself cannot be bound;
//   4. the chat key, which opens the typing bar (ui/chat/chat_bar) and takes the repeats and characters of that press;
//   5. the menu keys (ui/menu_key): in a world the cheat menu's opens and closes the Tools window and closes the typing
//      bar, in the main menu the server list's opens and closes the browser; a press is taken only
//      when it will act, then the repeats and characters too;
//   6. the free camera's key (ui/camera_key), taken the same way and only with cheats on, the camera's right held and
//      nothing holding the key from it. The ping key (ui/ping_key) looks at what 3 to 6 leave and takes nothing.
// What none of these takes goes to the game.

#pragma once

#include "coop/subscription/subscriber_list.h"

#include <string>

namespace ui::window_filter {

// Sets the filter. Once at boot, before the window is first subclassed.
void Init();

// The game's window came to the front: its own activation message said so, and said it had not been there. Called on the
// game thread, from a posted task. Add at install; add site: ui::skins_screen::Install (harness boot).
extern coop::subscription::SubscriberList<> cameToFront;

// What keeps the key `vk` of ours from acting this moment, in words, or null when nothing does: the chat
// bar, a dialog of ours, the pause menu, the window in the background, text the game owns, no session. The chat key and the
// ping key ask it. With `ignoreForeground` the foreground-window gate is left out. Game thread.
const char* OpenGate(unsigned vk, bool ignoreForeground);

// Why the chat key would not open the typing bar this moment, in words ("a dialog or window of the mod is up", "this
// process's window is not the foreground window", "no coop session is active"), or "" when nothing blocks it. The key opens
// the bar on the same answer, so it never differs from what a pressed key does. With `ignoreForeground` the
// foreground-window gate is left out: a dev drill in a window nobody has focused asks whether every OTHER gate holds.
// Game thread.
std::string ChatOpenBlocker(bool ignoreForeground = false);

// Dev (the chat, ping and Tools window drills): while set, a key of ours does not ask for the foreground window, so a key
// posted to an unfocused rig window acts. Every other gate holds.
void SetDrillForeground(bool on);

}  // namespace ui::window_filter
