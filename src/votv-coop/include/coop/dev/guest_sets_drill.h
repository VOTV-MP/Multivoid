// coop/dev/guest_sets_drill.h -- [dev] do guests' stored inventories follow the host's saves (row guest_sets_drill, env
// VOTVCOOP_GUEST_SETS_DRILL)? One peer, no guest. It plants the profile file of a made-up guest of its own, saves the world
// through the game's own save function and looks where the file's bytes stand.
//   solo    no session at any time: a quick save must take the file to the backup slot it writes, and a plain save made
//           after a later state of that file must bring the later state back to the main slot.
//   hosted  the rig's slot is a backup "<main>_SUB_<n>" with no profiles beside it, and the file stands under <main>: the
//           first plain save of the hosted world must not delete it, and the backup must hold the file too.
// It says `rig: VERDICT guest-sets PASS|FAIL|INVALID`: INVALID for a wait that ran out or a premise that does not hold. It
// removes only the files of its own guest (and, to set up `hosted`, the backup's set record). It neither installs nor
// subscribes to the save hook: that would do for the mod the work under test.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::guest_sets_drill {

// Sets the armed arm up, once, before any world loads: the rig loads the hosted arm's backup before the first pump tick.
// Boot thread.
void OnBoot();

// The pump tick's entry, with or without a session: one latched read when off. Game thread.
void Tick(coop::net::Session* session);

// A rig milestone (rig_ready.h): `solo-world` says the solo arm's world is up. An atomic only, so any thread.
void OnMilestone(const char* milestone);

}  // namespace coop::dev::guest_sets_drill
