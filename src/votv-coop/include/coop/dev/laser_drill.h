// coop/dev/laser_drill.h -- the angry bunny's lasers hurt the client it hunts (coop/creatures/creature_hit,
// coop/player/player_damage). laser_drill=run on BOTH peers: the host spawns an angry bunny 8 m past slot 1 and 3 m up and
// has it hunt slot 1 (served_player), for 30 s; slot 1 counts the hits the host delivered to it. The host says `rig:
// VERDICT laser PASS|FAIL|INVALID`: PASS when slot 1 was hit; a bound only says INVALID. Red: laser_hit_off (the host)
// leaves a laser's hit on a puppet undelivered. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::laser_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over, its bunny gone.
void OnDisconnect();

}  // namespace coop::dev::laser_drill
