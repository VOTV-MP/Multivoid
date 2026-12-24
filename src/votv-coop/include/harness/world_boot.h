// harness/world_boot.h -- WHICH gameplay world this process brings up, by whichever route, and
// what happens when one will not come up. Two routes, one concept: the story save this peer
// boots into, and the world a joiner downloads from its host. Both block the TimelineThread on a
// level load; the join's waits before it hold the frames' Menu phase (harness/pump.h). A hosted
// Play is not here: the game's own Start game loads that world, and coop/session/host_intent follows it.
// Starting a SESSION is not this module's business (harness/session_runtime.h).

#pragma once

namespace harness::world_boot {

// Boot story gameplay: LoadStorySave re-issues the open each tick while still at the splash or
// the menu (a single early open is dropped) and returns true once gameplay is reached; ~1.5 s
// between opens, blocking this worker until loaded or the ~120 s cap. `forceFresh` forces the
// blank New Game path (the menu-mode join's fallback); `slotOverride` loads that slot (the
// downloaded coop slot). `forceGameMode` carries the host's mode on both paths: the zcoop_ prefix
// matches no mode, and the blank New Game has no slot file to carry one at all.
bool BootStorySaveBlocking(bool forceFresh = false, const wchar_t* slotOverride = nullptr,
                           int forceGameMode = -1);

// The menu-mode join's world boot: wait for the save transfer (the session is already connecting
// at the menu), then load the downloaded slot. A failure at any step ends the join with a named
// reason and puts the player at the menu with the browser -- it does not fall back to a world of
// its own. It blocks the TimelineThread, so the play loop's abort branch cannot run meanwhile and
// the Cancel, the phase watchdog's abort and a dead session are drained here.
void DriveMenuModeJoinWorldBoot();

}  // namespace harness::world_boot
