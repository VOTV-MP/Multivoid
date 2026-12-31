// src/coop/dev/shared_things_acts.h -- private to coop/dev/shared_things_drill: the acts that are not one prop's use.

#pragma once

#include "coop/world/level_things.h"

#include <cstdint>
#include <string>

namespace coop::dev::shared_things_acts {

inline constexpr uint32_t kBottles = 4;   // the host leaves so many in the rack

bool Press(void* gun, const wchar_t* tool, void* thing);   // tool_<tool>_C at one thing
bool GoTo(coop::level_things::Kind kind);   // beside the first of the kind; true where the level has none
bool Use(coop::level_things::Kind kind);
bool GoHome();
bool PlayArcade();       // CLIENT: a round of the arcade ends with a record
bool Roll(void* dough);  // a hit of the rolling pin in the hand
bool Gift();          // CLIENT: the arirals' meal at its bed, by the gamemode's own graph
bool Scare();         // a mannequin's spawner run: whether it set one down here
void GrantSandbox(bool on);   // HOST: slot 1's right to the Sandbox menu

void WatchHeat(void* meal, bool host);                    // each tick: a hot meal cools by itself
std::string Words();                           // this world's part of the line
std::string Missing(bool guest);   // what should be there and is not

}  // namespace coop::dev::shared_things_acts
