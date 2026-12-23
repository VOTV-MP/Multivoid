// ui/help_marker.h -- the "(?)" beside a control: its longer help, shown as a tooltip.
//
// One drawer for every ImGui pane that carries one. The marker is an ImGui button with no frame, not
// plain text, so ImGui's own keyboard navigation can land on it, and IsItemHovered() answers true for
// an item that holds the nav focus: a player at the keyboard reads the help the same way a player at
// the mouse does. The text wraps at a fixed width, so a message is written as prose and not broken
// with newlines. The help is looked up in the catalog, and built, only on a frame it is shown: a marker
// that is not hovered costs no string work.

#pragma once

namespace ui::help_marker {

// Draw "(?)" at the cursor, on the current line (the caller places it with SameLine). `msgid` is the help
// text in English, a literal or a static (L10N_MARK at the call): it is translated while the tip is shown,
// and its address keys the widget's id, so two markers in one id scope need two different literals. Render
// thread, inside a frame.
void HelpMarker(const char* msgid);

}  // namespace ui::help_marker
