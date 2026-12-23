// ui/host_tools/host_tools_developer.h -- the window's Developer tab: the developer's tools a player has for its own
// screen, the position readout and the object labels with their switches and radius. A developer's tool is a kind of
// cheat, so the tab is offered while cheats are on and the developer switch is (coop/cheats/world_cheats::Developer), and
// each tool is the host's to grant (one it has not granted stands greyed). Its words are English. Game thread only.

#pragma once

namespace ui::host_tools {

class Tab;
Tab& DeveloperTab();

namespace developer {

// [dev] For the drills, while the tab is built: the position readout's square and the object labels' On square.
void* DevReadoutButton();
void* DevLabelsButton();

}  // namespace developer
}  // namespace ui::host_tools
