// coop/dev/hill_roller_drill.h -- [dev] the hill roller's drill (row hill_roller_drill; coop/world/hill_roller_sync).
//
// Set on the host and ONE client, with VOTVCOOP_CAN_DIR on both. The host births a hillRollerSpawner_C near its player and
// runs its box's begin overlap, as a player at the box does; the client must play the rumble, once.
// Red: event_cue_send_off on the client. Ends on `rig: VERDICT hill-roller PASS|FAIL|INVALID`. It MUTATES the world.
#pragma once

#include <windows.h>

namespace coop::dev::hill_roller_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::hill_roller_drill
