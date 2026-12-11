// coop/dev/save_backups_selftest.h -- [dev] the save browser's grouping of a save's backups, scanned against slots the game
// itself made (row save_backups_selftest, env VOTVCOOP_SAVE_BACKUPS_SELFTEST). On the host peer, once its world is up and the
// game's own save would run (coop::save_notice::RefusalNow), it calls the game's quick save twice (mainGamemode::save with
// quicksave on, which writes "<the host's slot>_SUB_<n>"), taking each backup's name from the engine's write notice, makes an
// orphan backup (a blank "<name>_SUB_1" whose main save it then deletes with the engine's DeleteGameInSlot; the game's own
// delete moves the main's file to a _bin folder, and leaves its backups orphaned the same way), and runs the browser's own
// scan (RefreshAsync, stage A on the game thread and stage B on its worker), judging only a scan it started. It expects the
// two backups under the host's save, the folder's rows (the main among them) in the game's slot-menu order, each backup named
// by its slot past the mode prefix, none of them listed beside their main, and the orphan listed on its own. Every slot it
// made is deleted again (slots a crashed run left, named "zcoopbk...", before it starts); the host's own save is never written.
// It says `rig: VERDICT save-backups PASS|FAIL|INVALID`: INVALID when the game's quick save wrote nothing, a slot could not
// be made or the scan could not run. Red: save_backups_selftest_group_off.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::save_backups_selftest {

// The pump tick's entry: one latched flag read when off. Arms once per process, on the first tick on which the host is
// ready. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::save_backups_selftest
