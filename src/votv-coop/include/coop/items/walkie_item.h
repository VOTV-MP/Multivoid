// coop/items/walkie_item.h -- the walkie-talkie in the player's hands: an item of ours in the game's own item tables
// (coop/items/walkie_rows), whose name says what state it is in and whose record keeps the charge of its battery.
//
// The right button with it in the hand switches it on and off. The left button takes the battery out into the inventory with the
// charge it has left, and with none in it puts in the most charged battery or accumulator the player carries; the bay stands open
// for a moment on the way, the battery in it. An accumulator goes to the game's own charger as any other. The charge runs by the
// game's clock while the walkie-talkie is on, faster while its player is heard, on the player's own machine only: the item is
// theirs. Both buttons work in a session only (the script gate is off outside one).
//
// A walkie-talkie saved before it had batteries, a plain prop_C, gets a full one the first time its player carries it. A save
// that holds one, opened without the mod, shows the game's error mesh in its place. What the item is for is coop/voice/walkie.
// Into a nightmare it does not follow its player (coop/items/walkie_behind). Game thread throughout.

#pragma once

#include <cstdint>

namespace coop::walkie_item {

// Boot, once, on the game thread, and every frame after until the tables have the rows.
void Install();
// The rows are in both tables.
bool Installed();
// `name` is a walkie-talkie's row, in whatever state.
bool IsWalkieName(const wchar_t* name);

// What the local player has on them, the hand counted: the best of what they carry. Flat is one with no battery or an empty one.
enum class Carried : uint8_t { None, Flat, Off, On };
Carried LocalCarries();

// The voice's poll, several times a second in a session: mends a walkie-talkie of an older save, finishes a battery's change, and
// spends the charge of the one in use by the game's clock while `needed` (the server rule that makes it matter). `heard`: the
// player was on the air with it at any time since the last call.
void Tick(bool needed, bool heard);
void OnDisconnect();

// The rows' names and descriptions again, in the language now chosen (harness/language_wiring).
void OnLanguageChanged();

}  // namespace coop::walkie_item
