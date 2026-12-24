// coop/dev/easter_drill.h -- [dev] IS THE EASTER EVENT ONE EVENT? Both peers, `easter_drill=run|join|rocket`
// (env VOTVCOOP_EASTER_DRILL), off by default.
//
// run:    slot 1 ends the first talk of the host's bunny, gives it the one egg it still asks for and ends its goodbye: the
//         host's must have laid its eggs, taken that egg and gone, with no angry bunny on either machine.
// join:   the host's bunny has laid its eggs before slot 1 is up; slot 1's copy must be past its first talk. Then an eaten
//         egg's spawner on the host must hide the copy and bring slot 1 the angry bunny.
// rocket: the host's zone plays its animation; slot 1's zone must play too and make a bunny of its
//         own, and slot 1 must end with the host's only.
// The HOST says `rig: VERDICT easter PASS|FAIL|INVALID`; only what the two machines measured fails it, and a time bound
// says INVALID. The game's achievement call is cancelled while the drill runs. Red: easter_sync_off on both.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::easter_drill {

void Tick(coop::net::Session* session);   // a latched read when off; game thread
void OnDisconnect();

}  // namespace coop::dev::easter_drill
