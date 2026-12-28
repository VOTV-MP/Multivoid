// coop/dev/easter_drill.h -- [dev] IS THE EASTER EVENT ONE EVENT? Every peer, `easter_drill=run|join|rocket`
// (env VOTVCOOP_EASTER_DRILL), off by default.
//
// run:    slot 1 ends the first talk of the host's bunny, holds the one egg it still asks for to it and ends its goodbye: each
//         egg place must have laid one egg, seen by both, slot 1's own place and copy run there must lay nothing, the
//         egg must have been taken and have left slot 1's hand, and the bunny must have gone, with no angry one on either machine.
// join:   three players: the host's bunny has laid its eggs before slot 2 is up; slot 2's copy must be past its first talk.
//         Then an eaten egg's spawner on the host must hide the copy and bring slot 2 the angry bunny.
// rocket: the host's zone plays its animation; slot 1's zone must play too, and slot 1 must end with the
//         host's bunny only.
// The HOST says `rig: VERDICT easter PASS|FAIL|INVALID`; only what the two machines measured fails it, and a time bound
// says INVALID. The game's achievement call is cancelled while the drill runs. Reds: easter_red, and births_red.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::easter_drill {

void Tick(coop::net::Session* session);   // a latched read when off; game thread
void OnDisconnect();

}  // namespace coop::dev::easter_drill
