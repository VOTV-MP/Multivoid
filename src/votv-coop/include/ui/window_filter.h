// ui/window_filter.h -- what Multivoid does with a message of the game's window before the game sees it: the one filter of
// coop/input/game_window_proc, run on the window procedure's thread. True means the message is consumed. The order:
//   0. the overlay's diagnostics, then ui/native_pointer (a drill's posted pointer) and the chat's lines (a new window
//      size); none of them consumes;
//   1. the key a Bind click waits for (ui/host_tools/event_binds), ahead of the modal keys, so Escape cancels the catch;
//   2. ui/native_keys: a modal surface takes its keys whole, so one Escape or Enter never also fires something below;
//   3. a key bound to a game event (ui/host_tools/event_binds), while nothing of ours is up, the pause menu is closed and no text
//      field would type it. The overlay's own keys cannot be bound;
//   4. the chat key, which opens the typing bar (ui/chat/chat_bar) and takes the repeats and characters of that press;
//   5. F1 (ui/menu_key), which opens and closes the Tools window and closes the typing bar; the ping key (ui/ping_key)
//      then looks at what 3 and 4 leave and takes nothing;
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

// Dev (the chat, ping and Tools window drills): while set, a key of ours does not ask for the foreground window, so a key
// posted to an unfocused rig window acts. Every other gate holds.
void SetDrillForeground(bool on);

}  // namespace ui::window_filter
