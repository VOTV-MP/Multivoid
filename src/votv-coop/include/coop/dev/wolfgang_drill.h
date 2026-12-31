// coop/dev/wolfgang_drill.h -- [dev] Wolfgang, the cave centipede, is the host's (`[dev] wolfgang_drill=play|join`;
// VOTVCOOP_WOLFGANG_DRILL, on both peers, with VOTVCOOP_CAN_DIR). The host says `rig: VERDICT wolfgang PASS|FAIL|INVALID`;
// a bound only says INVALID, the copy's arrival, its chain and its end included. Steps and (reds):
//   body  -- the host's stands on the guest once, with as many segments, trailing its head, read once its chain is
//            pulled out (births_red=host on the host; wolfgang_red=body).
//   hunt  -- the host's own goes for the pumpkin, and until that hunt is over the guest's copy takes no target
//            (mirror_brain_red=centipedeHead_C on the guest).
//   cave  -- the guest's own cave spawner bears none (births_red=guest on the guest).
//   young -- the young of a Wolfgang born beside a parent stand on the guest once each, at the host's size.
//   end   -- the host's go, and no segment stays on the guest (wolfgang_red=end).
//   join  -- one that stood before the guest came is there with its body.

#pragma once

#include <windows.h>

namespace coop::dev::wolfgang_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::wolfgang_drill
