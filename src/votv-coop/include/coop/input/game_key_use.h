// coop/input/game_key_use.h -- is a key, or a key with modifiers, one the game itself binds? A hotkey the mod takes
// from the window procedure never reaches the game, so a key the game's own table binds (E for "use", W for "Forward")
// would be silently lost to the player. The answer is read from the game's input settings (ue_wrap/engine/input_settings:
// every action and axis row), never from a list of ours, so a key the player rebinds in the game's own screen is judged
// as the game has it now.
//
// A bare key is the game's when any row is on it. A key with modifiers is the game's when a row is on the key and
// either asks for exactly those modifiers, or asks for fewer and one of the extra modifiers is itself a key the game
// binds (the player holds Shift to run, so Shift+E is a press the game would have taken as "use"). A modifier the game
// does not bind frees the combination. The names of the rows' keys are the engine's own (the table in game_key_use.cpp,
// taken from the names in the game's executable): a character key such as Asterix is resolved through the keyboard layout
// in use; the names of mouse, gamepad, touch and motion keys are skipped as not a keyboard key.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop::input::game_key_use {

// The modifier bits of a combination (the encoding the event keybinds save in multivoid.ini).
constexpr uint8_t kCtrl = 1u << 0;
constexpr uint8_t kShift = 1u << 1;
constexpr uint8_t kAlt = 1u << 2;

enum class Kind : uint8_t {
    Free,          // the game binds nothing this press would take
    KeyUsed,       // a row is on the key with the same modifiers
    ModifierUsed,  // a row is on the key, and a modifier of the combination is a key the game binds too
    Unreadable,    // the game's table, or a row of it, could not be read: unknown, so the key is not offered as free
};

struct Verdict {
    Kind kind = Kind::Free;
    std::string actions;     // the game's actions on the key, comma-joined, as the game names them
    std::string modifier;    // ModifierUsed: "Ctrl", "Shift" or "Alt"
    std::string modActions;  // ModifierUsed: the game's actions on that modifier
};

// The game's keys as a table of rows, each on a Windows virtual-key code with the modifiers it requires. One read serves
// every key judged against it. `readable` is false only when the settings or a row of them could not be read: such a table
// judges every key Unreadable, never Free.
struct Row {
    uint16_t vk = 0;       // a keyboard key (rows on mouse or gamepad keys are left out)
    uint8_t need = 0;      // kCtrl | kShift | kAlt the row requires
    std::string action;
};
struct Table {
    bool readable = false;
    std::vector<Row> rows;
};

// Read the game's input settings once. Game thread.
Table ReadTable();

// Judge the press `vk` (a Windows virtual-key code) held with `mods` (kCtrl | kShift | kAlt) against `table`. Any thread.
Verdict Check(const Table& table, uint16_t vk, uint8_t mods);

}  // namespace coop::input::game_key_use
