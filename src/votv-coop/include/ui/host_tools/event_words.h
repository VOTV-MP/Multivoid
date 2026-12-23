// ui/host_tools/event_words.h -- the words the Tools window shows an event's row and a refused event key in. Each is the
// player's language as it is now; neither holds an engine pointer, so any thread may ask.

#pragma once

#include <string>

namespace ui::host_tools::event_binds {
struct BindRefusal;
}

namespace ui::host_tools::event_words {

// The native trigger time as a surface shows it: an HH:MM anchor as it is, the table's words translated.
const char* EventTimeText(const char* time);

// Why the key was not bound, or why a saved one was removed, as one line; empty when `refusal` names none.
std::string EventRefusalText(const event_binds::BindRefusal& refusal);

}  // namespace ui::host_tools::event_words
