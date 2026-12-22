// ui/window_filter.h -- what Multivoid does with a message of the game's window before the game sees it. The one filter of
// coop/input/game_window_proc, which owns the subclass of the window and calls this on every message, on the window
// procedure's thread. True means the message is consumed and goes no further.
//
// The order, and why it is this one:
//   0. the overlay's two diagnostics, which count the messages consumed below too;
//   1. ui/native_pointer: records a drill's posted pointer and consumes nothing. First, so the pointer a click handler reads
//      is already the one of the very message that causes the click;
//   2. ui/native_keys: the keys of our native screens. A modal surface takes them whole, so nothing below may act on its
//      Escape and Enter: one press must not answer a dialog and also close the chat or fire an event;
//   3. a key bound to a game event (ui/cheat_event_binds), while no overlay surface holds input, the pause menu is
//      closed and no text field would type it (F1 to F24 type nothing, so those pass a field). The overlay's own keys cannot
//      be bound (overlay_hotkeys::FunctionOnKey refuses them), so it may stand before them;
//   4. ui/imgui_overlay: its keys, ImGui's input and the swallow while one of its surfaces is up. Last, for it takes
//      everything while it captures.

#pragma once

namespace ui::window_filter {

// Sets the filter. Once at boot, before the window is first subclassed and before the overlay's Init, on which it does not
// depend: the native screens' keys work whether or not the overlay comes up.
void Init();

}  // namespace ui::window_filter
