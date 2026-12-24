// coop/dev/halloween_drill.h -- [dev] ARE THE HALLOWEEN PUMPKINS ONE SET WITH ONE COUNT? Both peers,
// `halloween_drill=run|join` (env VOTVCOOP_HALLOWEEN_DRILL), off by default.
//
// Each machine makes a halloweenMaster_C whose begin play never runs (it would turn the clock back and call visitors),
// puts it on its gamemode, lays pumpkin places and runs the master's own mint, as the game's start does.
// run:  slot 1 must hold the host's pumpkins and none of its own; it takes one of them, the host takes another, and both
//       must be gone at slot 1 with the count at 1 and then 2 on both machines.
// join: the host mints and takes one before slot 1 is up; slot 1 must hold those left and none of its own.
// The HOST says `rig: VERDICT halloween PASS|FAIL|INVALID`; only what the client measured or the host's count fails it, and
// a time bound says INVALID. Red: halloween_sync_off on both. Lines tagged [HALLOWEEN-DRILL].

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::halloween_drill {

void Tick(coop::net::Session* session);   // a latched read when off; game thread
void OnDisconnect();

}  // namespace coop::dev::halloween_drill
