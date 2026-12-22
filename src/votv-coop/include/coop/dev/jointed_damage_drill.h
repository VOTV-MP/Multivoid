// coop/dev/jointed_damage_drill.h -- a client's swing breaks a jointed prop for every player (coop/props/prop_pry_sync,
// coop/props/hit_target_prop). jointed_damage_drill=run on every peer, slot 2 joining last: the host lays the basement's
// secret wall, one swing from broken, before slot 1; slot 1 swings a crowbar from its hand at its copy; the host's copy must
// break, and slot 1's and the later slot 2's must stand freed with the host's joints broken. The host says `rig: VERDICT
// jointed PASS|FAIL|INVALID`; a bound only INVALID. Red jointed_damage_off. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::jointed_damage_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::jointed_damage_drill
