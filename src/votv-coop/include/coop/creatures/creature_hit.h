// coop/creatures/creature_hit.h -- what a creature is, for the code that judges a hit on a player.
//
// The one place that knows it: an actor is a creature when the element registry names it an Npc element, or a prop of a
// parked family (the murder kerfur) -- the real creature on the host, its mirror on a client. coop/player/player_damage
// asks it for the caller of a hit and delivers only a hit whose creature's family is parked
// (coop/creatures/npc_mirror_brain.h): that family's mirror makes no hit of its own, so the host's hit is the only one. A
// family whose mirror still hits keeps today's pair of hits and is never delivered. Game thread.

#pragma once

namespace coop::creature_hit {

// Is `actor` a creature (npc_mirror_brain::CarriesFamily of its element). False for null and for an actor with no
// element.
bool IsCreature(void* actor);

// Is `actor` a creature of a parked family (npc_mirror_brain::IsParkedClass of its class), a walking mannequin, which
// crosses as a prop with its copy's damage timer off, a Firetank's flame, or a hitter no client makes: the Thunder Wisp's
// zap, the angry Easter bunny's laser?
bool IsDelivered(void* actor);

// Does a guest ever hold a copy of `actor` that a delivered hit could name as its source? Answered by its class: false
// for a hitter no machine but the host's ever has (the zap and the laser above), true for every other, so that a creature not
// enrolled yet or still adopting keeps its name. A hit of no copy travels nameless: the victim's addDamage takes its null
// branch, which costs the same, lights the damage marker on all four sides instead of the hitter's, and gives no knock,
// which only a hit above 25 has. Game thread.
bool HasCopy(void* actor);

// [dev] A drill's red: while `on`, every delivered hit keeps its hitter's name. Game thread.
void DevNameAll(bool on);

}  // namespace coop::creature_hit
