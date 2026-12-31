// coop/config/config_registry_rows_dev_light_string.inc -- the [dev] row of the drill of the hung strings of lights
// (coop/dev/light_string_drill.h). Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(light_string_drill, "light_string_drill", "dev", "off", "off|on|red", "VOTVCOOP_LIGHT_STRING_DRILL",
    "Drill of the hung strings of lights (the host and client 1; `rig: VERDICT light_string`): the joiner finds what the host "
    "hung and took down around its save's cut, each player hangs one with the item in its hand and takes the other's down, and "
    "one string that both take gives one item. red -- the lane says nothing (FAIL). It MUTATES the world.")
