// coop/dev/kerfur_hold_drill.h -- [dev] what an Omega carries (the kerfur_hold_drill row, VOTVCOOP_KERFUR_HOLD_DRILL, the
// host and one client, VOTVCOOP_CAN_DIR on both; MUTATES the world).
//
// The client takes a floppy disc in hand; the host spawns an Omega within its reach. The client runs take_object on its copy, a
// reflected call the seat takes as it takes the radial's. Give: the host's Omega must carry a disc, and the
// client must see that prop's copy attached to its copy of the Omega, at the host's height, with its own hand empty. Take back: the client must
// have that disc, by the key the host gave it, in its inventory, and the host neither in the Omega's hands nor in the world. With `stay` the drill ends
// after the give, so a player who joins then finds the Omega carrying. The peer that sees a wrong state says FAIL, judged
// a few seconds after the other's mark; a step the drill itself could not run is INVALID.

#pragma once

#include <windows.h>

namespace coop::dev::kerfur_hold_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::kerfur_hold_drill
