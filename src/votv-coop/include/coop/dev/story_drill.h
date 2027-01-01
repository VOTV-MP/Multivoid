// coop/dev/story_drill.h -- [dev] the drill of what story events, the Ariral ship, the Antibreather's cave and the
// Halloween pumpkins play and show on a guest's machine, the row story_drill: the host and client 1, which the rig
// rejoins once; the host leads and says `rig: VERDICT story PASS|FAIL|INVALID`. Each send's leg runs first with the send
// (for an actor of the world-actor lane, its enrolment) held back, so the guest has nothing, then as it is; what the
// guest's own machine refuses, and the puppet at the cave's music, run once. A bound says
// INVALID only, and no player walks or is teleported. What a run leaves (achievements, the save, its mails) stays in the
// rig's own Saved folder, which every autonomous run is pointed at, never in the player's.
//
// world (a fresh story game, set to 01:00; the ship's tick is refused on both, so neither the sun nor a look ends it):
// the boar war's and the hill roller's rumbles, the jumping alien, the radar blips, the salt pile, the angry church and
// the guest's own strike; the ship, the guest's box refused, the fighter's flyby, the cave, the guest's own block and the
// host's puppet at the cave's music. Then the guest comes again, once, to what both halves left.
//
// halloween (a fresh world with new_game_mode=halloween, enableHolidays=1 and world.holidays=halloween): the level's
// pumpkins, a take by each player, a quiet count, the thirteenth and its horde, then the guest comes again.

#pragma once

#include <windows.h>

namespace coop::dev::story_drill {

// The drill's thread, spawned by the harness when the row is on; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::story_drill
