// ui/world_rules_window.h -- "Rules of this world": the window the pause menu's Players page opens for every player. On the
// left the co-op rules (the host's replicated server settings, in the Settings section's order and words); on the right the
// game's own world rules, shown by the game's own list with its controls disabled, the mode, and which rules differ from the
// game's defaults. Hovering a line of either says what it does in the strip under the list. It reads and writes nothing.
// The co-op values follow the host's changes while the window is open; the world rules are read once each time it opens,
// since nothing changes them in a running world. Game thread.

#pragma once

namespace ui::world_rules_window {

// Once, at boot: the window follows the server settings.
void Install();

// Builds the window and shows it over the menu. A no-op while it is open, or with no session.
void Open();
// Takes it down, `why` named in the log. A no-op while it is closed.
void Close(const char* why);

}  // namespace ui::world_rules_window
