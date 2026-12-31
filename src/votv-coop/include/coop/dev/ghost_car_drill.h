// coop/dev/ghost_car_drill.h -- [dev] the two-game drill of the ghost car (ghostcar_C), the row ghost_car_drill on the host and
// client 1. The host leads and says 'rig: VERDICT ghost-car PASS|FAIL|INVALID'.
// The client's box is entered first, through its own overlap handler, then the client is stood on the road below it and the
// host's box is entered: the car drives down the road into the client's body on the host. box: the client ends with that one
// car. hit: once the car's own graph has called the knock-down on the host, the client's own player falls. The log says how the
// car struck: by its own drive, turned at the client after a miss, or by its handler alone.
// The client's count and its fall are read behind a marker the host sends after the car; a bound says INVALID.
// Not covered: the box's hour. Reds (ghost_car_red, both peers): box, hit.

#pragma once

#include <windows.h>

namespace coop::dev::ghost_car_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::ghost_car_drill
