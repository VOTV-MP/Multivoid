// coop/config/config_registry_rows_dev_settings_check.inc -- the [dev] row of the settings check drill
// (coop/dev/settings_check_drill.h). Included by config_registry_rows_dev_siblings.inc, so the row keeps its place in every
// expansion of the list. The entry form is config_registry_rows.inc's.

CFG_ENUM(settings_check_drill, "settings_check_drill", "dev", "off", "off|on|red", "VOTVCOOP_SETTINGS_CHECK_DRILL",
    "Drill (solo, one peer launched to the main menu, with drill_cursor=1): points the settings sweep and the tidy at a "
    "file it writes into the mod's data folder, never at multivoid.ini, and judges the Settings file dialog: a retired key "
    "alone opens nothing; a differing duplicate, an invalid value and an unknown key are each named, and neither the unknown "
    "key's value nor a retired key's name is shown; Tidy up the file leaves the first duplicate in use and turns the other "
    "lines into comments, losing none; Back closes it and multivoid.ini is as it was; the same findings do not open it "
    "again, changed ones do, and behind another dialog it waits its turn. The row settings_told is given back as found and "
    "the drill's file is deleted. Says `rig: VERDICT settings-check PASS`, FAIL at the first failed check, or INVALID. "
    "'red' (developer red arm, never set): the tidy leaves the differing duplicate as it was, so it must FAIL naming the "
    "second line.")
