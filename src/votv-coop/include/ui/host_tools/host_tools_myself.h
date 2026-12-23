// ui/host_tools/host_tools_myself.h -- the window's Myself tab, which every player has: a player's tools for its own body.
// Unstuck for everyone, Restore my vitals for the host, Teleport to the host for a guest with the cheats right, the free
// camera and the position readout as the host grants them (a tool it has not granted stands greyed). Game thread only.

#pragma once

namespace ui::host_tools {

class Tab;
Tab& MyselfTab();

namespace myself {

// [dev] For the drill, while the tab is built: its three movement and vitals buttons.
void* DevUnstuckButton();
void* DevRestoreButton();
void* DevTeleportButton();

}  // namespace myself
}  // namespace ui::host_tools
