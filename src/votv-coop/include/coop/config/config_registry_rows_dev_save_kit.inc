// coop/config/config_registry_rows_dev_save_kit.inc -- the [dev] rows of the save kit's selftest
// (coop/dev/save_kit_selftest.h). Included by config_registry_rows_dev_siblings.inc at its end, as _dev_vulkan.inc
// is, so the rows keep their place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(save_kit_selftest, "save_kit_selftest", "dev", false, "VOTVCOOP_SAVE_KIT_SELFTEST",
    "Dev selftest (the host peer, once its world is up): turns the autoscreenshot setting on if it was off, calls the "
    "game's own save, waits for the engine's world-save notice and puts the setting back; then on that slot's file "
    "calls every piece of the save kit (the preview read, the texture import and its size, a scratch image showing "
    "it, the rule and unlock readers) and checks each, and reads a copy cut short inside the preview, in memory, "
    "expecting it refused and counted. Says 'rig: VERDICT save-kit PASS|FAIL|INVALID'; INVALID when the game's save "
    "wrote no preview or a piece could not be judged. Red arm: save_kit_selftest_truncate_off.")
CFG_FLAG(save_kit_selftest_truncate_off, "save_kit_selftest_truncate_off", "dev", false,
    "VOTVCOOP_SAVE_KIT_SELFTEST_TRUNCATE_OFF",
    "Developer red arm of the save kit selftest (row save_kit_selftest): never set. The cut-short read is skipped "
    "while the selftest still claims it was refused, so the refusal count the selftest compares does not rise "
    "and it must say FAIL.")
