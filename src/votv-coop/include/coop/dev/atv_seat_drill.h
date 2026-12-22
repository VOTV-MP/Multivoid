// coop/dev/atv_seat_drill.h -- [dev] the ATV seat drill: the host drives an ATV it spawned in open ground and a client takes its
// passenger seats by the use key. Armed by the `atv_seat_drill` row on the host and every client; the row's help names each value's
// peers and mp.py arguments. `green` is two peers and nine steps, among them the rider's view (atv_seat_drill_view). `trio` is
// three peers: one client drives, the other rides, then quits and joins again while the host rides. Each step is decided on the events of
// coop/interactables/atv_drill_events and the host's blocks, and the run ends on `rig: VERDICT atv-seat PASS|FAIL|INVALID`. The
// second client says `atv-seat: REJOIN` for the rig's `--rejoin-marker` and is told it is the rejoined life by
// VOTVCOOP_ATV_SEAT_REJOIN=1 (`--rejoin-env`). The peers order their steps through harness/autotest/peer_signal
// (VOTVCOOP_CAN_DIR, an absolute path).

#pragma once

#include <windows.h>

namespace coop::dev::atv_seat_drill {

// The drill thread for the harness dispatch (CreateThread): the host, or the client in slot 1 or 2.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::atv_seat_drill
