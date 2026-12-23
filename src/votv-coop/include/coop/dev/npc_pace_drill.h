// coop/dev/npc_pace_drill.h -- [dev] the creature copies' pace drill (row npc_pace_drill; coop/creatures/npc_mirror_pace).
//
// Set on the host and ONE client, with VOTVCOOP_CAN_DIR on both. The host births a kerfur, stops its own ticks and walks it
// by hand, first past the players and then 150 m off. Over five seconds of each walk the client counts the frames on which
// its copy was moved: every one near, at most a third far. When the far walk ends the copy must stand at the host's place.
// Red: npc_pace_off on the client. Ends on `rig: VERDICT npc-pace PASS|FAIL|INVALID`. It MUTATES the world.
#pragma once

#include <windows.h>

namespace coop::dev::npc_pace_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::npc_pace_drill
