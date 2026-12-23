// ui/host_tools/host_tools_creatures.h -- the window's Creatures tab, for the host and a solo game: the game's creatures
// the host can spawn and the entries a developer tool adds (ui/host_tools/dev_creature_entries), each spawned in front of
// this player through coop/dev/spawn_npc. The host's creature lanes show them to every client. Game thread only.

#pragma once

#include <string>

namespace ui::native_row_list { class List; }

namespace ui::host_tools {

class Tab;
Tab& CreaturesTab();

namespace creatures {

// [dev] For the drill, while the tab is built: the list, the rank of a name (-1 when it is not listed), the picked name and
// the Spawn button.
ui::native_row_list::List* DevList();
int DevRankOf(const std::string& name);
std::string DevPicked();
void* DevSpawnButton();

}  // namespace creatures
}  // namespace ui::host_tools
