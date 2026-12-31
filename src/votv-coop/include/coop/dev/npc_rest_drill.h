// coop/dev/npc_rest_drill.h -- [dev] the resting creature's drill (row npc_rest_drill; coop/creatures/npc_pose_rest).
//
// Set on the host and ONE client, with VOTVCOOP_CAN_DIR on both. The host births twenty kerfurs by its player and stops their
// ticks, so they stand still. Over ten seconds the poses due for the first must be under a third of those offered
// (judged at once), and the stream's bytes are said. Then the host moves the first once: the step's pose must be sent,
// and the client's copy must stand at the new place.
// Red: npc_pose_rest_off on the host. Ends on `rig: VERDICT npc-rest PASS|FAIL|INVALID`. It MUTATES the world.
#pragma once

#include <windows.h>

namespace coop::dev::npc_rest_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::npc_rest_drill
