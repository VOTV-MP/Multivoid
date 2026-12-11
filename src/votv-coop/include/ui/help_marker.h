// ui/help_marker.h -- the "(?)" beside a control: its longer help, shown as a tooltip.
//
// One drawer for every F1 pane that carries one. The marker is an ImGui button with no frame, not
// plain text, so ImGui's own keyboard navigation can land on it, and IsItemHovered() answers true for
// an item that holds the nav focus: a player at the keyboard reads the help the same way a player at
// the mouse does. The text wraps at a fixed width, so a message is written as prose and not broken
// with newlines.

#pragma once

namespace ui::help_marker {

// Draw "(?)" at the cursor, on the current line (the caller places it with SameLine). `translated` is
// the already-translated help text; it keys the widget's id as well, so two markers in one id scope
// need different text. Render thread, inside a frame.
void HelpMarker(const char* translated);

}  // namespace ui::help_marker
