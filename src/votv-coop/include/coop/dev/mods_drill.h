// coop/dev/mods_drill.h -- [dev] ARE THE OTHER MODS BESIDE OURS COUNTED RIGHT, AND TOLD ONCE PER SET?
//
// `mods_drill` on, one hosted world. The drill plants mod folders of its own under the Windows TEMP folder, and the census of
// this run reads those in place of the install's, so no real Mods folder is touched. Two parts, each decided on an event:
//   census  at boot: the census of the planted folders against the expected set (enabled.txt and mods.txt, a manifest, a broken
//           one and one over 64 KB, a name over 64 characters, a shipped mod, our own package, paks). A difference is FAIL at
//           once, naming what was missed.
//   notice  at the host's `hosting`: the game's hint feed raises the line once (its picture: coop-screenshots/mods-popup.png);
//           a second milestone says nothing; a changed version says it again; an emptied set says nothing and empties the row.
// `mods_drill_red=no_enabled` leaves enabled.txt unread, so the census part must end FAIL. The verdict is
// `rig: VERDICT mods PASS|FAIL|INVALID`, and the host gives the row mods_told back as it found it. A client with the row on reads
// the planted folders too and its notice tells them at `joined`, which leaves them in its row until its next run.

#pragma once

#include "coop/mod_environment/mod_environment.h"

namespace coop::dev::mods_drill {

// For coop::mod_environment::Run, before its census: with the row on, plants the folders, judges their census and gives the
// census those roots (and, for the red, without enabled.txt). Untouched with the row off.
void TakeRoots(coop::mod_environment::Roots& roots, bool& readEnabledTxt);

// Subscribes to the rig_ready milestones; before coop::mods_notice::Install, so the row is emptied before the notice reads it.
void Install();

// Once per game-thread pump tick, after the hint feed's own Tick. A no-op unless the drill is under way.
void Tick();

}  // namespace coop::dev::mods_drill
