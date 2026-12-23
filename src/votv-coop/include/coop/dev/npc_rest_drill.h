// coop/dev/npc_rest_drill.h -- [dev] the resting creature's drill (row npc_rest_drill; coop/creatures/npc_pose_rest).
//
// Set on the host and ONE client, with VOTVCOOP_CAN_DIR on both. The host births a kerfur by its player and stops its ticks,
// so it stands still. Over ten seconds the poses due for it must be under a third of those offered. Then the host moves it
// once, and the client's copy must stand at the new place.
// Red: npc_pose_rest_off on the host. Ends on `rig: VERDICT npc-rest PASS|FAIL|INVALID`. It MUTATES the world.
#pragma once

#include <windows.h>

namespace coop::dev::npc_rest_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::npc_rest_drill
