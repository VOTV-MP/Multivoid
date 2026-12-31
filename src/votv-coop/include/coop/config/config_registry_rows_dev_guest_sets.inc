// coop/config/config_registry_rows_dev_guest_sets.inc -- the [dev] row of the drill of guests' stored inventories beside
// the host's saves (coop/dev/guest_sets_drill.h). Included by config_registry_rows_dev_siblings.inc at its end, so the row
// keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(guest_sets_drill, "guest_sets_drill", "dev", "off", "off|solo|hosted", "VOTVCOOP_GUEST_SETS_DRILL",
    "Developer drill on one peer with no guest: a made-up guest's profile file is planted, the game's own save is called and "
    "the drill looks where the file stands. solo = no session: a quick save must take it to the backup slot, a plain save "
    "after a later state must bring that back to the main slot. hosted = the save row names a backup with no profiles "
    "beside it: the first plain save must not delete the file and the backup must hold it. Says 'rig: VERDICT guest-sets "
    "PASS|FAIL|INVALID'.")
