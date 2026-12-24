// coop/dev/dish_server_drill.h -- [dev] a two-peer drill that measures what the servers' respawn button does to the
// farm (the dish_server_drill row, VOTVCOOP_DISH_SERVER_DRILL=measure, BOTH peers, VOTVCOOP_CAN_DIR on both). The host
// drives, the guest runs the host's commands, and each prints the farm as it holds it, lines
// `dish_server_drill: TABLE <name> box|dish|sum ...`, for the tables start, before, host-in-call (host), after-0s
// (guest), after-settled, guest-press, one-gone and rejoined. It reads and judges nothing: the host alone says
// `rig: VERDICT dish_server_drill PASS -- measured`, or INVALID with the step it stopped in. MUTATES the world: a box
// broken and upgraded, every dish's box respawned on both peers, one box destroyed by the guest.
// The guest is relaunched once (the rig's --rejoin, at `dish_server_drill: the guest is ready to be relaunched`).

#pragma once

#include <windows.h>

namespace coop::dev::dish_server_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::dish_server_drill
