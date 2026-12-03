// coop/dev/atv_engine_drill.h -- [dev] the ATV engine drill: the engine of an ATV another peer drives is heard on this peer's
// copy, decided on events the ATV lane records (coop/interactables/atv_drill_events), never a clock.
// Two peers, armed by `atv_engine_drill=<mode>` on BOTH: the host picks an ATV; the DRIVER walks to it, sits, holds the throttle,
// lets go and gets off; the LISTENER reads its own copy's engine components. The mode says who is who: `on` the client in slot 1
// drives and the host listens, `host_drives` the host drives and the client listens, `join` is `host_drives` with the listening
// client leaving and rejoining while the host holds the throttle (mp.py --rejoin; the second life is told by
// VOTVCOOP_ATV_ENGINE_REJOIN=1). The listener's steps:
//   0 a baseline, one read: the engine loop (`audio_car_drive_loop`) is inactive before any seat, the drive-start component
//     before any throttle
//   1 at the seat's change to the driver (the subscribers have run): the loop is active, and the start played with its cue
//     (a live seat: the start cue component `audio_car_start_Cue` active) or without it (the rejoined copy's snapshot seat:
//     inactive)
//   2 when its copy takes the driver's throttle: the drive-start component (`audio_car_drive_start`) is active
//   3 at the seat's change to empty: the loop and the drive-start component are inactive
// A component that cannot be read is INVALID, never "inactive". The listener says `rig: VERDICT atv-engine PASS|FAIL|INVALID`;
// either peer's FAIL or INVALID is marked for the other, and a time bound can only say INVALID. The reds are the rows
// `atv_engine_sound_off`, `atv_engine_throttle_off` and `atv_engine_stop_off` on the listener: step 1, 2 and 3 must FAIL;
// `atv_engine_adopt_cue` (join mode) plays the start cue for the snapshot's seat: the rejoined copy's step 1 must FAIL.
#pragma once

#include <windows.h>

namespace coop::dev::atv_engine_drill {

// The drill thread for the harness dispatch (CreateThread): the host, or the client of slot 1; any other client takes no part.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::atv_engine_drill
