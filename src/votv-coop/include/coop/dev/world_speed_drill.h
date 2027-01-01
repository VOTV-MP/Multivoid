// coop/dev/world_speed_drill.h -- a time clock's world speed is the host's on every copy (coop/world/world_speed_sync).
// world_speed_drill=run or client on every peer, slot 2 joining last; `client` has slot 1 press its own copy of the
// host's clock, `run` the host its own. Four legs, each a speed read off the live world on the host's marker: press (slot 1
// runs at the clock's speed), rest (slot 1 sleeps, wakes and takes it again), join (slot 2 has it), hostwake (the host
// sleeps and wakes, slot 1 is back with it). The host says `rig: VERDICT worldspeed PASS|FAIL|INVALID`; a bound only
// INVALID. Reds world_speed_red, one per leg. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::world_speed_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::world_speed_drill
