// ue_wrap/engine/input_settings.h -- the keys the game itself binds: every row of its UInputSettings object's
// ActionMappings and AxisMappings (the player-writable key table the game's own rebind screen edits). A read of the
// class default object's two arrays, the arrays' offsets and each row's size and member offsets all read from the engine's
// own property and struct tables (never constants), so a row that does not read makes the table unreadable; no gameplay
// or network logic.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::input_settings {

// One row: the game's action or axis, the key it is on as the engine names it ("E", "LeftShift", "SpaceBar"), and the
// modifiers an action row requires (an axis row requires none).
struct KeyUse {
    std::string action;
    std::string key;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool axis = false;
};

// Every action row then every axis row. False, with `out` unspecified, when the settings object or an array cannot be
// read: an unreadable table is not an empty one. Game thread.
bool ReadMappings(std::vector<KeyUse>& out);

// What the player presses for the action `action` ("use", "rotate"): the key of its first keyboard or mouse row, as the
// engine displays it (UKismetInputLibrary::Key_GetDisplayName, so in the game's language). Empty when the table or the
// name does not read, or no keyboard or mouse key is on the action. Game thread.
std::wstring KeyLabelOf(const std::string& action);

}  // namespace ue_wrap::input_settings
