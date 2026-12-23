// ui/host_tools/spawn_menu_strip.h -- "Count" and "Spawn at" in the game's spawn menu, right of "Show spoilers", for the
// host or a solo player, whenever the menu is up. Each is a button that flips between its answers, so nothing of ours
// ever holds the keyboard in this menu. With one prop in front of the player the game's own spawn runs; any other choice
// is cancelled at the script gate and asked of coop::cheats::SpawnItem, and a spawn that does not come off says why in
// the hint feed. A vehicle row ignores both, and says so. The chosen player is kept by player number: when they leave,
// the choice is "in front of me" again. Both choices start over at a world change and at a session's end. A guest's
// menu gets no strip. Game thread.

#pragma once

#include <string>

namespace ui::host_tools::spawn_menu_strip {

// Once, at boot: the key's own press gets the strip into a menu the game opens itself.
void Install();

// The menu is up: build the strip into it if this widget has none yet.
void OnMenuShown();

// The mod's language changed (coop/language): the strip leaves the menu and is built at its next showing; the choices stay.
void OnLanguageChanged();

// A session ended: one prop, in front of me.
void ResetChoices();

// [dev] The strip's two buttons, null without a strip, what they are turned to (a count; kCheatInFront or the chosen
// player's slot now), and the target of the last request the strip made, -1 before one. Game thread.
void* CountButton();
void* TargetButton();
int Count();
int Target();
int LastAsked();
// [dev] What the Spawn at button reads for "in front of me".
std::wstring InFrontText();

}  // namespace ui::host_tools::spawn_menu_strip
