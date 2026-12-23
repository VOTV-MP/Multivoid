// ui/cheat_event_words.h -- the words an event's row and a refused event key are shown in, for every surface that shows the
// events (the F1 pane and the Tools window). Each is the player's language as it is now; neither holds an engine pointer, so
// any thread may ask.

#pragma once

#include <string>

namespace ui::cheat_panes {

struct BindRefusal;

// The native trigger time as a surface shows it: an HH:MM anchor as it is, the table's words translated.
const char* EventTimeText(const char* time);

// Why the key was not bound, or why a saved one was removed, as one line; empty when `refusal` names none.
std::string EventRefusalText(const BindRefusal& refusal);

}  // namespace ui::cheat_panes
