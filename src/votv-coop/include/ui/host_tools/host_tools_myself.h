// ui/host_tools/host_tools_myself.h -- the window's Myself tab, which every player has: a player's tools for its own body.
// Unstuck for everyone, Restore my vitals for the host, Teleport to the host for a guest with the cheats right, the free
// camera and the position readout as the host grants them (a tool it has not granted stands greyed). With the dev keys on
// (coop/dev/dev_gate), one row more: the developer's object labels, their switches and radius. Game thread only.

#pragma once

namespace ui::host_tools {

class Tab;
Tab& MyselfTab();

namespace myself {

// [dev] For the drill, while the tab is built: its movement and vitals buttons, the free camera's button and the position
// readout's square, and the object labels' On square.
void* DevUnstuckButton();
void* DevRestoreButton();
void* DevTeleportButton();
void* DevFreecamButton();
void* DevReadoutButton();
void* DevLabelsButton();

}  // namespace myself
}  // namespace ui::host_tools
