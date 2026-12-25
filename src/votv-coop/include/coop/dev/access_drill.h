// coop/dev/access_drill.h -- [dev] the drill of a password changed while the game runs (the access_drill row,
// VOTVCOOP_ACCESS_DRILL, both peers, VOTVCOOP_CAN_DIR on each, the host listed on a master with no password). The host
// changes it in the Players page's window by posted clicks and keys; the guest leaves to the menu and joins by address.
// Steps: open (the list's row, unlocked, with names), lock (the guest stays; the row is locked and hides the names),
// wrong (the earlier guess is refused), right (the new password lets in), during (a join caught between challenge and
// proof by a change is asked again and not counted as a guess), unlock (an empty box asks nobody). The host alone says
// `rig: VERDICT access PASS|FAIL|INVALID`. Reds: the host's access_red row (coop/dev/access_red.h).

#pragma once

#include <windows.h>

namespace coop::dev::access_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::access_drill
