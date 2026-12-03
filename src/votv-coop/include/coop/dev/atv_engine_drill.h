// coop/dev/atv_engine_drill.h -- [dev] the ATV engine drill: the engine of an ATV another peer drives is heard on this peer's
// copy, decided on the seat table's announced changes (coop/interactables/atv_drill_events), never a clock.
// Two peers, armed by `atv_engine_drill=on` on BOTH: the host picks an ATV and does not drive it; the client in slot 1 walks to
// it, sits, holds the throttle, lets go and gets off. The host reads its own copy's engine loop (`audio_car_drive_loop`):
//   1 at the seat's change (the subscribers have run): active, after a baseline read that found it inactive
//   2 with the driver's throttle shown on the copy: still active
//   3 at the seat's change to empty: inactive
// The host says `rig: VERDICT atv-engine PASS|FAIL|INVALID`; either peer's FAIL or INVALID is marked for the other, and a time
// bound can only say INVALID. The red is the row `atv_engine_sound_off` on the host: step 1 must FAIL.
#pragma once

#include <windows.h>

namespace coop::dev::atv_engine_drill {

// The drill thread for the harness dispatch (CreateThread): the host, or the client of slot 1; any other client takes no part.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::atv_engine_drill
