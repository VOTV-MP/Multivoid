// coop/creatures/creature_births.h -- the rule of a creature's birth on a guest: the host's game makes every creature, and a
// guest's game makes none but what single player makes for one player alone. A creature is a class on the NPC allowlist or a
// child of one (coop/creatures/creature_class).
//
// The refusal is a pre hook on GameplayStatics.BeginDeferredActorSpawnFromClass, which every Blueprint birth and every spawn
// of our own passes. While a client session runs it cancels a creature's birth, so the caller reads null, except: our own
// mirror spawn (a mirror scope is open), the save load (mainGamemode_C::loadObjects and loadTriggers, whose twins the join
// adopts), a visited map's (the source actor, or a component's owner, is in one), and the births that are each player's own
// (the module's table: the Arir Slapper of the treehouse, of the gamemode's wake and of a stolen thing, and Wolfgang's egg).
// Single player and a host pay the hook's step over the parameters and one session flag.

#pragma once

namespace coop::creature_births {

// The refusal's hook, once for the process, installed when GameplayStatics is listed. Safe every tick. Game thread.
void Install();

}  // namespace coop::creature_births
