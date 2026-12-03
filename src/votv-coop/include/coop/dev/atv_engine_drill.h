// coop/dev/atv_engine_drill.h -- [dev] the ATV engine drill: the engine of an ATV another peer drives is heard on this peer's
// copy, decided on events the ATV lane records (coop/interactables/atv_drill_events), never a clock. Two peers, armed by
// `atv_engine_drill=<mode>` on BOTH: the host picks an ATV; the DRIVER walks to it, sits, holds the throttle, lets go, gets off;
// the LISTENER reads its own copy's engine components. `on`: the client in slot 1 drives, the host listens. `host_drives`: the
// host drives, the client listens. `join`: `host_drives`, the listening client leaving and rejoining on the host's held throttle
// (mp.py --rejoin; the second life: VOTVCOOP_ATV_ENGINE_REJOIN=1). The listener's steps:
//   0 a baseline, one read: the loop (`audio_car_drive_loop`) is inactive before any seat, the drive-start component before a throttle
//   1 at the seat's change to the driver: the loop is active, the start cue (`audio_car_start_Cue`) active for a live seat only
//   2 when its copy takes the driver's throttle: the drive-start component (`audio_car_drive_start`) is active, as the lane read it
//     at the edge (the sound follows the ATV's course after it)
//   3 at the seat's change to empty: the loop and the drive-start component are inactive
// An unreadable component is INVALID, never "inactive". The listener says `rig: VERDICT atv-engine PASS|FAIL|INVALID`; either
// peer's FAIL or INVALID is marked for the other, and a time bound can only say INVALID. The reds are the rows `atv_engine_sound_off`,
// `atv_engine_throttle_off`, `atv_engine_stop_off` (steps 1, 2, 3 must FAIL) and, in join mode, `atv_engine_adopt_cue`, which plays
// the start cue for the snapshot's seat (the rejoined copy's step 1 must FAIL), all on the listener.
#pragma once

#include <windows.h>

namespace coop::dev::atv_engine_drill {

// The drill thread for the harness dispatch (CreateThread): the host, or the client of slot 1; any other client takes no part.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::atv_engine_drill
