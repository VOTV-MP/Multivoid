// ui/host_tools/spawn_menu_guest.h -- the menu a guest gets when this mod opens it (not in Sandbox): no toolgun half,
// no row a player is not offered, and an Alt-click that sets nothing. Its items are asked of the host at the click
// (coop/cheats/menu_click). A Sandbox game's own menu is not touched: the mod never opens it there. Game thread.

#pragma once

namespace ui::host_tools::spawn_menu_guest {

// The watches stand while the switch is on (ui/host_tools/spawn_menu_tools), which holds the script gate then.
void Arm(bool on);

// The menu was just opened by the switch: trim it, when this player is a guest.
void OnOpened();

}  // namespace ui::host_tools::spawn_menu_guest
