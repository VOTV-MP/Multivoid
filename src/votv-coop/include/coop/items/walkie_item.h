// coop/items/walkie_item.h -- the walkie-talkie: an item of ours in the game's own item tables. It is a plain prop_C, the
// game's class for every item with no class of its own, under two rows of `list_props`, "walkie" switched on and "walkie_off"
// switched off, and one row of the shop's `list_store`. The switch is therefore the item's name: the game saves it, and every
// lane that carries an item (the hand, a drop, a container, an order, the host's kept inventories) carries it with no message
// of its own. The rows are added at the first frames of the process on every peer, before a world reads the tables, and the
// game draws the icons itself. The meshes come from assets/paks/walkie.pak; without it the item wears the row it was copied
// from. A save that holds one, opened without the mod, shows the game's error mesh in its place.
//
// The switch is the right button with the item in the hand, in a session (the script gate is off outside one). What the item
// is for is coop/voice/walkie. Game thread throughout.

#pragma once

#include <cstdint>

namespace coop::walkie_item {

// Boot, once, on the game thread, and every frame after until the tables have the rows: a table that is not up yet is asked
// again, a refusal is said once and final.
void Install();
// The rows are in both tables.
bool Installed();

// What the local player has on them, the hand counted: the best of what they carry.
enum class Carried : uint8_t { None, Off, On };
Carried LocalCarries();

// The rows' names and descriptions again, in the language now chosen (harness/language_wiring).
void OnLanguageChanged();

}  // namespace coop::walkie_item
