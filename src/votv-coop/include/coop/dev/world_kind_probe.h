// coop/dev/world_kind_probe.h -- [dev] what each world's game mode says it is, read where it can be asked.
//
// world_identity calls a world Gameplay when its name carries "ntitled" and Other for every other name, which is the
// menu, the preload, the tutorial maps and, since a save can now open on a map of the game's sandbox list, flatgrass, pit,
// nevada and the rest. Whether those are gameplay to the mod is a question of what the game itself makes of them, and the
// game's own answer sits in the world's gamemode: the one the world holds as its authority, whether it says it is the
// main menu (the begin play of mainGamemode_C sets it for a level it does not know), and the game mode the save selects.
// With the row world_kind_probe on, a script-gate POST on each mainGamemode_C begin play logs one line naming them, the
// gamemode already up when the watch went live included, once. Read-only: nothing is written and no verdict is said.

#pragma once

namespace coop::dev::world_kind_probe {

// The frame tail's entry (harness::pump::TickFrameTail): one latched read when the row is off. With it on, takes the script
// gate for the process, watches the gamemode's begin play and logs the gamemode already up once the watch is live. Game thread.
void Tick();

}  // namespace coop::dev::world_kind_probe
