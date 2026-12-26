// coop/config/config_registry_rows_dev_skin_list_drill.inc -- the [dev] row of the skin list drill (coop/dev/skin_list_drill.h),
// included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_STRING(skin_list_drill, "skin_list_drill", "dev", "", "VOTVCOOP_SKIN_LIST_DRILL", false,
    "[dev] Drill, at the main menu, one machine, changes nothing: the names the skin list must hold, separated by commas, "
    "`!name` one it must not; empty is off. It prints the list ('[SKIN-LIST]' lines), loads each wanted skin's mesh and texture "
    "and says `rig: VERDICT skin-list PASS|FAIL|INVALID`. Read by coop/dev/skin_list_drill.h.")
