// coop/config/config_registry_rows_dev_skin_rig.inc -- the [dev] rows of the skin rig drill (coop/dev/skin_rig_drill) and
// its red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(skin_rig_drill, "skin_rig_drill", "dev", false, "VOTVCOOP_SKIN_RIG_DRILL",
    "Drill (every peer; `rig: VERDICT skin-rig`): with a player wearing a kerfur skin, the first six asks whether its "
    "class is loading are answered yes. The host says PASS once a rig is built after them with a template that is no "
    "scene component skipped and the host's own body wears its skin; any peer says FAIL when such a template was read "
    "or a class still loading was walked.")
CFG_FLAG(scs_rig_scene_check_off, "scs_rig_scene_check_off", "dev", false, "VOTVCOOP_SCS_RIG_SCENE_CHECK_OFF",
    "Developer red arm (every peer) of the skin rig drill: a template that is no scene component has its transform read "
    "at SceneComponent's offsets, as before, past the template's own memory (FAIL).")
CFG_FLAG(skin_wait_off, "skin_wait_off", "dev", false, "VOTVCOOP_SKIN_WAIT_OFF",
    "Developer red arm (every peer) of the skin rig drill: a kerfur skin is put on without waiting for its class, so a "
    "class still loading is walked (FAIL).")
