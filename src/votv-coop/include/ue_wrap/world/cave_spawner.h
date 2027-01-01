// ue_wrap/world/cave_spawner.h -- the spawner at the Antibreather's cave (antibreatherSPawner_C).
//
// The level places one. Its `block`, on a 5 s timer, hides its `blockRock` and drops the rock's collision while its
// creature lives (and sets `canPlay`), and shows it again once the creature is gone and player 0 is past 50 m. The
// `caveEntryCheck` sphere is the mouth of the cave. Game thread.

#pragma once

namespace ue_wrap::cave_spawner {

// The level's spawner, or null while none is loaded.
void* Find();

// Whether its rock is shown (`shut`), and its `canPlay`. False when either cannot be read.
bool Read(void* spawner, bool& shut, bool& canPlay);

// The rock shown or hidden, its collision with it (3 or 0), and `canPlay`, as the block's own writes. False when a
// write did not run.
bool Write(void* spawner, bool shut, bool canPlay);

// Whether `actor` stands in its `caveEntryCheck`.
bool StandsInEntry(void* spawner, void* actor);

// The rock's collision as the engine holds it (0 none, 3 query and physics), or -1 when it cannot be read.
int RockCollision(void* spawner);

}  // namespace ue_wrap::cave_spawner
