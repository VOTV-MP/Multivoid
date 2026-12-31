// coop/dev/jointed_damage_drill.h -- a client's swing breaks a jointed prop for every player (coop/props/prop_pry_sync,
// coop/props/hit_target_prop). jointed_damage_drill=run on every peer, slot 2 joining last: the host lays the basement's
// secret wall, one swing from broken, before slot 1; slot 1 swings a crowbar from its hand at its copy; the host's copy and
// slot 1's must stand freed with all their joints broken, and so must the later slot 2's. The host then pries a radiator
// loose beside slot 1, which swings at it and pushes its copy as the game's attack does: the two copies must rest within
// 5 cm. The host says `rig: VERDICT jointed PASS|FAIL|INVALID`, each judgement after the served swing or an ordered line
// behind the states it reads; a refused swing is FAIL only when the election did not run or the copy took no damage (any
// other reason is INVALID), and a bound only INVALID. Reds jointed_damage_off=1|forced. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::jointed_damage_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::jointed_damage_drill
