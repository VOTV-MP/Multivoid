// coop/dev/easter_drill.h -- [dev] the drill of the Easter event, the row easter_drill: the host and client 1, which the rig
// rejoins once; the host leads and says `rig: VERDICT easter PASS|FAIL|INVALID`. The rocket, the talk, the goodbye, the zap
// and the lasers run first with the send or the ask held back, or the hitter named, so that the guest lacks them, then as
// they are. The angry bunny's pick is read beside each player in turn, and the last egg is given with the host counted as
// out of hearing. A bound says INVALID only, no player walks or is teleported (the drill moves the bunnies to the
// players), and the achievement is cancelled on both.
//
// run (a fresh story game with enableHolidays=1 and world.holidays=easter): the zone's rocket; the guest's talk, its eggs
// and its goodbye; the Thunder Wisp's zap on the guest; the angry bunny, whom it goes for and its lasers; then the guest
// comes again to what the angry bunny left.

#pragma once

#include <windows.h>

namespace coop::dev::easter_drill {

// The drill's thread, spawned by the harness when the row is on; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::easter_drill
