// coop/dev/story_drill.h -- [dev] the drill of what a story event plays and shows on a guest's machine
// (coop/world/event_show_sync, coop/world/church_state_sync), the row story_drill: the host and client 1, which the rig
// rejoins once; the host leads and says `rig: VERDICT story PASS|FAIL|INVALID`.
// Each leg runs twice, first with that row's send (for the blips and the pile, their enrolment) held back, so the guest
// has nothing, then as it is. Legs: the boar war's rumble, the hill roller's, the jumping alien, the radar blips, the
// salt pile, the angry church (with the guest's own strike refused). Then the guest leaves and comes again to one pile,
// one cutout that is up and the church as the host has it. A bound says INVALID only.

#pragma once

#include <windows.h>

namespace coop::dev::story_drill {

// The drill's thread, spawned by the harness when the row is on; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::story_drill
