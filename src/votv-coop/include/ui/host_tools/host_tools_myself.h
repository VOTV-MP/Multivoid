// ui/host_tools/host_tools_myself.h -- the window's Myself tab, which every player has: a player's tools for its own body.
// Restore my vitals for the host, Teleport to the host for a guest with the cheats right, and the free camera as the host
// grants it (greyed until then). Game thread only.

#pragma once

namespace ui::host_tools {

class Tab;
Tab& MyselfTab();

namespace myself {

// [dev] For the drill, while the tab is built: its movement and vitals buttons and the free camera's button.
void* DevRestoreButton();
void* DevTeleportButton();
void* DevFreecamButton();

}  // namespace myself
}  // namespace ui::host_tools
