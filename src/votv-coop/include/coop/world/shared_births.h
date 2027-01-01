// coop/world/shared_births.h -- whose a birth is. A shared birth is a creature's (coop/creatures/creature_class) or a
// listed world actor's (coop/world/world_actor_sync, IsListed): the host's game makes it, and a guest's game makes none
// but what single player makes for one player alone.
//
// The refusal is a pre hook on GameplayStatics.BeginDeferredActorSpawnFromClass, which every Blueprint birth and every spawn
// of our own passes. While a client session runs it cancels a shared birth, so the caller reads null, except: our own
// mirror spawn (a mirror scope is open), the save load (mainGamemode_C::loadObjects and loadTriggers, whose twins the
// join adopts, but for the classes the host's snapshot brings, kHostBrings), a visited map's (the source actor, or a
// component's owner, is in one), and the births of the module's table, which are each player's own (the Arir Slappers,
// Wolfgang's egg, a guest's own shot, cigarette, bee box, bottle, nest and toilet). Cancelled there too, shared class or
// not: a birth by a client's copy of a murder kerfur's grave (coop/world/murderfur_grave) or of the madness event's master
// (coop/world/madness_sync), by a corpse in a locker (lockerCorpse_C), by a green fire's copy (coop/world/greenfire_sync)
// from its ending's start until it is gone, session or none, and a crushed roach's husk (coop/creatures/roach_consume).
// Without a client session the hook costs its step over the parameters, an empty list's test and one flag. The host's
// enrolment reads the same table (OwnOf). The sleep events' actors (a bed event, a treehouse sleep, a dreamer) are the
// host's alone and no shared birth: a client refuses them from any source (coop/world/sleep_events).

#pragma once

#include "ue_wrap/core/ufunction_hook.h"  // CallerFrame

#include <cstdint>

namespace coop::shared_births {

// Whose a birth is. A guest's game refuses the host's and keeps the two others.
enum class Own {
    Hosts,          // the host's
    EachPlayers,    // each player's game makes its own, and the host's is not enrolled
    EachAndShared,  // each player's game makes its own, and the host's is one the guests see
};

// Whether a birth of `cls` is a shared one: a creature's or a listed world actor's. False for null. Game thread.
bool IsShared(void* cls);

// Whose the birth of `cls` by `source`'s code in `frame` is, from the table of births that are one player's own. A null
// source is the host's. Game thread.
Own OwnOf(void* source, void* cls, const ue_wrap::ufunction_hook::CallerFrame& frame);

// The refusal's hook, once for the process, installed when GameplayStatics is listed. Safe every tick. Game thread.
void Install();

// How many births this process has refused, for the drill. Game thread.
uint32_t RefusalTotal();
uint32_t RefusalsOf(const wchar_t* className);  // of one class

}  // namespace coop::shared_births
