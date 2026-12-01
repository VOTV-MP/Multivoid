// coop/dev/drive_deny_drill.h -- [dev] a denied rack take's drive is reaped by the host when its row came BEFORE the deny
// (the drive_deny_drill row, VOTVCOOP_DRIVE_DENY_DRILL, both peers, VOTVCOOP_CAN_DIR on both; MUTATES the world).
//
// The host drops a drive rack holding one row. The client spawns a drive carrying that row (what a take from the rack
// gives); it goes to the host as the client's fresh birth and its row follows, which the host takes. The host then empties
// the slot, as the take that won, and hands the rack lane the loser's take of that slot as slot 1's, through the lane's
// own receive entry. The row came first, so the deny must destroy the drive at once:
//   HOST   -- reads the drive's copy at the return: still live is FAIL; after the client reports its copy gone, PASS.
//   CLIENT -- its drive must be destroyed by the host's destroy, which reaches every peer.
// `rig: VERDICT drive-deny PASS|FAIL|INVALID`. The red is drive_take_reap_off on the host: the deny finds no drive among
// the rows the host took lately, the drive stands, FAIL at the host's reading. Lines: "drive-deny: ..." (progress).

#pragma once

#include <windows.h>

namespace coop::dev::drive_deny_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::drive_deny_drill
