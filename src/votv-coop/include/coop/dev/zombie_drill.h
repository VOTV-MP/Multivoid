// coop/dev/zombie_drill.h -- [dev] DOES A ZOMBIE WEAR ONE SKIN AND RISE FROM THE GROUND ON EVERY MACHINE? Both peers,
// `zombie_drill=run|join` (env VOTVCOOP_ZOMBIE_DRILL), off by default.
//
// run:  slot 1 in, the HOST drops six zombies beside it. The CLIENT watches its copies: each must hide, be seen with its
//       mesh below the ground, and then stand at its full height, in the skin the host's wears.
// join: the six are up before slot 1 is in; its copies must show at their full height in the host's skins.
// The HOST judges each zombie by its element id and says `rig: VERDICT zombie PASS|FAIL|INVALID`; only what the client
// measured fails it, and a time bound says INVALID. Red: zombie_sync_off on both. Lines tagged [ZOMBIE-DRILL].

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::zombie_drill {

void Tick(coop::net::Session* session);   // a latched read when off; game thread
void OnDisconnect();

}  // namespace coop::dev::zombie_drill
