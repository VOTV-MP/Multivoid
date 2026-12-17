// coop/config/config_registry_rows_dev_skin_rig.inc -- the [dev] rows of the skin rig drill (coop/dev/skin_rig_drill) and
// its red arm. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(skin_rig_drill, "skin_rig_drill", "dev", false, "VOTVCOOP_SKIN_RIG_DRILL",
    "Drill (every peer; `rig: VERDICT skin-rig`): with a player wearing a kerfur skin, the skin's effect rig is built "
    "and reads no transform off a construction-script template that is no scene component. The host says PASS once a "
    "rig is built here with such a template skipped; any peer says FAIL when one was read.")
CFG_FLAG(scs_rig_scene_check_off, "scs_rig_scene_check_off", "dev", false, "VOTVCOOP_SCS_RIG_SCENE_CHECK_OFF",
    "Developer red arm (every peer) of the skin rig drill: a template that is no scene component has its transform read "
    "at SceneComponent's offsets, as before, past the template's own memory (FAIL).")
