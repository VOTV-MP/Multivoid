// ui/window_filter.h -- what Multivoid does with a message of the game's window before the game sees it: the one filter of
// coop/input/game_window_proc, run on the window procedure's thread. True means the message is consumed. The order:
//   0. the overlay's diagnostics, which count the consumed messages too;
//   1. ui/native_pointer records a drill's posted pointer, first, so a click handler reads the pointer of its own message;
//      a change of the window's size is told to the chat's lines (ui/chat/chat_lines). Neither consumes;
//   2. the key a Bind click waits for (ui/cheat_event_binds), ahead of the modal keys, so Escape cancels the catch;
//   3. ui/native_keys: a modal surface takes its keys whole, so one Escape or Enter never also fires something below;
//   4. a key bound to a game event (ui/cheat_event_binds), while no overlay surface holds input, no window or dialog of
//      ours is up, the typing bar is down, the pause menu is closed and no text field would type it. The overlay's own keys
//      cannot be bound;
//   5. the chat key, which opens the typing bar (ui/chat/chat_bar) and takes the repeats and characters of that press.
//      It needs no ImGui. F1 with the bar up closes it here and is passed on;
//   the ping key (ui/ping_key) looks at what 4 and 5 leave and takes nothing: it says why a press of its key that went to
//      one of them did not ping;
//   6. ui/imgui_overlay: its keys, ImGui's input, and the swallow while one of its surfaces is up. Last, since it takes
//      everything while it captures.

#pragma once

#include <string>

namespace ui::window_filter {

// Sets the filter. Once at boot, before the window is first subclassed and before the overlay's Init, on which it does not
// depend: the native screens' keys and the chat key work whether or not the overlay comes up.
void Init();

// What keeps the key `vk` of ours from acting this moment, in words, or null when nothing does: an overlay surface, the chat
// bar, a dialog of ours, the pause menu, the window in the background, text the game owns, no session. The chat key and the
// ping key ask it. With `ignoreForeground` the foreground-window gate is left out. Game thread.
const char* OpenGate(unsigned vk, bool ignoreForeground);

// Why the chat key would not open the typing bar this moment, in words ("a surface holds input (console)", "this
// process's window is not the foreground window", "no coop session is active"), or "" when nothing blocks it. The key opens
// the bar on the same answer, so it never differs from what a pressed key does. With `ignoreForeground` the
// foreground-window gate is left out: a dev drill in a window nobody has focused asks whether every OTHER gate holds.
// Game thread.
std::string ChatOpenBlocker(bool ignoreForeground = false);

// Dev (the chat and ping drills): while set, a key of ours does not ask for the foreground window, so a key posted to an
// unfocused rig window acts. Every other gate holds.
void SetDrillForeground(bool on);

}  // namespace ui::window_filter
