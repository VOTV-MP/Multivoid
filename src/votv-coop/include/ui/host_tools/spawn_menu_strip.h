// ui/host_tools/spawn_menu_strip.h -- "Count" and "Spawn at" in the game's spawn menu, right of "Show spoilers", for the
// host or a solo player, whenever the menu is up. Each is a button that flips between its answers, so nothing of ours
// ever holds the keyboard in this menu. With one prop in front of the player the game's own spawn runs; any other choice
// is cancelled at the script gate and asked of coop::cheats::SpawnItem. A vehicle row ignores both, and says so. A
// guest's menu gets no strip. Game thread.

#pragma once

namespace ui::host_tools::spawn_menu_strip {

// Once, at boot: the key's own press gets the strip into a menu the game opens itself.
void Install();

// The menu is up: build the strip into it if this widget has none yet.
void OnMenuShown();

// [dev] The strip's two buttons, null without a strip, and what they are turned to (a count; kCheatInFront or a slot).
// Game thread.
void* CountButton();
void* TargetButton();
int Count();
int Target();

}  // namespace ui::host_tools::spawn_menu_strip
