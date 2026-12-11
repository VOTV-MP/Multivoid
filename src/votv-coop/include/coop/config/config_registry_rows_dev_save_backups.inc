// coop/config/config_registry_rows_dev_save_backups.inc -- the [dev] rows of the save backups selftest
// (coop/dev/save_backups_selftest.h). Included by config_registry_rows_dev_siblings.inc at its end, as
// _dev_save_kit.inc is, so the rows keep their place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(save_backups_selftest, "save_backups_selftest", "dev", false, "VOTVCOOP_SAVE_BACKUPS_SELFTEST",
    "Dev selftest (the host peer, once its world is up): calls the game's quick save twice so the game writes two backups "
    "of the host's save, makes a third backup whose main save it deletes, runs the save browser's scan and checks that the "
    "two backups sit under their main save, the folder rows in the game's slot-menu order, that none is listed beside its "
    "main, and that the orphan is listed on its own; then deletes every slot it made. Says 'rig: VERDICT save-backups "
    "PASS|FAIL|INVALID'; INVALID when the game's quick save wrote nothing, a slot could not be made or the scan could not run. Red arm: "
    "save_backups_selftest_group_off.")
CFG_FLAG(save_backups_selftest_group_off, "save_backups_selftest_group_off", "dev", false,
    "VOTVCOOP_SAVE_BACKUPS_SELFTEST_GROUP_OFF",
    "Developer red arm of the save backups selftest (row save_backups_selftest): never set. Instead of the game's quick save "
    "it makes a scratch main save and two copies of it under names the game's classifier does not take for a backup "
    "(\"<main>_BAK_zcoopbk<n>\"), so the scan is fed an unclassified list and lists them beside the main; the selftest "
    "must say FAIL.")
