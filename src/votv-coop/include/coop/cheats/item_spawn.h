// coop/cheats/item_spawn.h -- spawn a row of the game's list in the host's world, beside a player or at a point: the one
// mechanism under the host's Items tab and under a player's request for one. A row is a prop, or a creature.
//
// Beside a player, a prop with a class of its own (/Game/objects/prop_<name>) is spawned as that class and every other row
// by the gamemode's own spawn verb; at a point the verb spawns every row, as the spawn menu's click does. Either way it is a
// host spawn, which the host's prop lane or its creature lane expresses to every client; this module sends nothing itself. A
// name is judged against the game's own list first (coop/cheats/item_catalog). Game thread, on the host or in a solo game.

#pragma once

#include "ue_wrap/core/types.h"

#include <string>
#include <string_view>
#include <vector>

namespace coop::cheats::item_spawn {

enum class Result : unsigned char {
    Ok,           // every requested prop was spawned
    NotReady,     // the game has not filled its list of props in this world yet
    UnknownItem,  // the game lists no such prop, or its class does not load
    NoPlace,      // the body to place them by has no place yet (no such player, no pose, no world)
    Failed,       // the class loaded and the spawns came to nothing
};

// The name of the class `name` would be spawned as: its own class, or the class the game's list row names; with `atPoint`
// the row's class alone, which is what SpawnAt's verb makes. `cls`, when asked, gets that class. False for a name the game
// does not list, a list not filled yet, and a row that names no class (a plain prop). The host's judge tests it for what a
// player is offered and whether it is a creature. Game thread.
bool SpawnClassName(std::string_view name, std::wstring& className, void** cls = nullptr, bool atPoint = false);

// Spawn `count` of the row `name` beside the player in `slot` (0 = the host's own body): when `inFront`, 2 m ahead of
// where that player looks, else at the player. `made` gets the actors that came into the world, `listed` (when asked) the
// name as the game's list spells it (any casing of `name` is taken). Game thread.
Result Spawn(std::string_view name, int count, int slot, bool inFront, std::vector<void*>& made,
             std::wstring* listed = nullptr);

// Spawn one of the row `name` at `at`, facing `yawDeg`, by the gamemode's own spawn verb: its class, its collision rule
// and its turn are those of the spawn menu's click. `made` and `listed` as Spawn's. Game thread.
Result SpawnAt(std::string_view name, const ue_wrap::FVector& at, float yawDeg, std::vector<void*>& made,
               std::wstring* listed = nullptr);

}  // namespace coop::cheats::item_spawn
