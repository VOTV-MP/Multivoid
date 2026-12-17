// coop/dev/world_kind_probe.h -- [dev] what each world's game mode says it is, read where it can be asked.
//
// What a world is to the mod is what the game's own mode makes of it, and that sits in the world's gamemode: the one the
// world holds as its authority, whether it says it is the main menu (the begin play of mainGamemode_C sets it for the
// menu only), and the game mode the save selects. world_identity decides the kind from them. With the row world_kind_probe
// on, a script-gate POST on each mainGamemode_C begin play logs one line naming them and the kind world_identity gives
// that world and the save state the game holds (its editor, the GameInstance's slotName
// and save_gameInst), the gamemode already up when the watch went live included, once, and then one census line of the
// world's actors by class (the total and the top 25). The census is taken once more at the host session's start. Read-only:
// nothing is written and no verdict is said.

#pragma once

namespace coop::dev::world_kind_probe {

// The frame tail's entry (harness::pump::TickFrameTail): one latched read when the row is off. With it on, takes the script
// gate for the process, watches the gamemode's begin play and logs the gamemode already up once the watch is live. Game thread.
void Tick();

// With the row on: one census line of the current world's actors by class, tagged `when`. One pass over the whole object
// array. Game thread; with the row off it returns at once and touches nothing.
void CensusIfOn(const char* when);

}  // namespace coop::dev::world_kind_probe
