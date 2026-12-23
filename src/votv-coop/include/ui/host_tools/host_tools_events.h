// ui/host_tools/host_tools_events.h -- the window's Events tab, for the host and for a guest with the cheats right: the
// game's events in folding kinds with a search, and the picked one's pane (ui/host_tools/host_tools_event_pane). A guest is
// offered only the events the host's judge allows a player. Game thread only.

#pragma once

#include <string>

namespace ui::native_row_list { class List; }

namespace ui::host_tools {

class Tab;
Tab& EventsTab();

namespace events {

// Once, from the window's Install: the binds' changes.
void Install();

// [dev] For the drill, while the tab is built: the rows shown, headers among them, the rank of an event's row (-1 when it
// is not shown) and the list; the pane's reads are ui/host_tools/host_tools_event_pane's.
int DevCount();
int DevRankOf(const std::string& name);
ui::native_row_list::List* DevList();

}  // namespace events
}  // namespace ui::host_tools
