// ue_wrap/engine/save_level.h -- the level a save opens on, by the rule the game's own loader uses.
//
// The game's slot menu opens a loaded save in two ways (ui_saveSlots.cpp:103-128). A save whose saved level is the main
// level (untitled_1) or none opens on the save's mainMap, the map a new Sandbox world was given at creation (:395, and the
// class default untitled_1 for every other save); any other saved level is a sub-level and opens as itself when
// lib_C::isSublevelAllowed lets a save sit there, and the game ends where it does not. Both boots of ue_wrap/engine
// (a saved slot and a blank new game) open what this says. The fields are read off the loaded save and the allowance
// asked of the game's own function: no table of ours stands in for either.
//
// A level the game does not ship is refused with its reason, never opened as the main level in its place: the answer is the
// engine's asset registry's (ue_wrap/world/map_assets), the same index the engine resolves a map package from.
//
// The level is then opened the way the game's own Load button opens it, by lib_C::loadLevel (OpenLevelAsTheGameDoes): a
// level outside the game's short list is treated by mainGamemode's begin play as tampered unless the GameInstance holds
// the option string that verb stamps, and a console `open` never stamps it. Game thread.

#pragma once

#include <string>

namespace ue_wrap::save_level {

// What the boot does with the save: the level to open, as the save names it, and the rule that picked it.
struct Opening {
    std::wstring level;     // the level's name, the FName the game passes to lib_C::loadLevel
    std::wstring why;       // for the log: which rule picked it
};

// What Resolve found. Retry is an answer that is not there yet (the function library or the asset registry is not ready):
// the poll asks again, `refusal` says what is awaited, and nothing is latched. Refused is final.
enum class Result { Resolved, Retry, Refused };

// The opening of `save` (a loaded saveSlot_C). Refused, with `refusal` naming why, when no level can honestly be opened: the
// fields do not resolve, the save names no map, the game does not let a save sit on its saved level, the registry holds no
// such map. Retry when the game's own answer cannot be had yet.
Result Resolve(void* save, Opening& out, std::wstring& refusal);

// Opens `level` by calling lib_C::loadLevel(level, <the game's option>, clearSubArea = true) on the game's own function
// library, the call ui_saveSlots makes for its Load button. `author` is the actor that asks, the call's world context; the
// live gamemode when null. False when the function or the live gamemode (its world
// context) does not resolve, said as an error and never answered with a console `open`; true when the call was made (the
// travel itself runs after, on the engine's next frame). Game thread.
bool OpenLevelAsTheGameDoes(const std::wstring& level, void* author = nullptr);

}  // namespace ue_wrap::save_level
