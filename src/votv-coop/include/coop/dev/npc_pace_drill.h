// coop/dev/npc_pace_drill.h -- [dev] the creature copies' pace drill (row npc_pace_drill; coop/creatures/npc_mirror_pace).
//
// Set on the host and ONE client, with VOTVCOOP_CAN_DIR on both. The host births twenty kerfurs, stops their own ticks and
// walks them by hand, first past the players and then 150 m off. Over five seconds of each walk the client counts the
// frames on which the first one's copy was moved: every frame near, at most a third of them far, and every frame of
// the far walk again while the client zooms on it and while it looks from the copy's place; and it says what the copies
// took a frame. A walk is judged when its counts are in, and no walk follows a FAIL. When they end the copy must stand
// at the host's place.
// Reds, on the client: npc_pace_off and npc_pace_from_body. Ends on `rig: VERDICT npc-pace PASS|FAIL|INVALID`. It
// MUTATES the world.
#pragma once

#include <windows.h>

namespace coop::dev::npc_pace_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::npc_pace_drill
