// coop/config/config_registry_rows_dev_settings_opener.inc -- the [dev] rows of the settings-opener drill
// (coop/dev/settings_opener_drill): its switch and its red arm. Included by config_registry_rows_dev_siblings.inc, so each row keeps
// its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(settings_opener_drill, "settings_opener_drill", "dev", false, "VOTVCOOP_SETTINGS_OPENER_DRILL",
    "Drill, a client at the main menu (no net.role, drill_cursor on, the browser not auto-opened) with net.online_services off "
    "('rig: VERDICT settings-opener PASS|FAIL|INVALID'). It opens the browser, presses its Open Settings with posted window "
    "messages, waits for the game's Settings with the mod's sections, and checks, on the opener's own callback, that the Online "
    "services control lies inside the settings scroll box and that the cursor the opener moved onto it hovers it (its label is "
    "yellow, the settings description panel reads its description), and that moving the cursor onto the next row ends it (the label "
    "is not yellow, the panel reads the other row's description). It then runs the "
    "settings screen's Back and waits for the browser to be on show again with its notice, and repeats the press, the checks and the "
    "Escape from the Join by code window. FAIL at once when a handled click opened no Settings, when Settings opened with none of the "
    "mod's sections, when the row is out of view, when the label is not yellow or the panel does not read its description with the "
    "cursor on the row, or when it stays yellow after the cursor moved onto another row. INVALID when the game window is not in front.")
CFG_ENUM(settings_opener_red, "settings_opener_red", "dev", "off", "off|no_scroll|no_move", "VOTVCOOP_SETTINGS_OPENER_RED",
    "Developer red arm of the settings-opener drill; never set. no_scroll -- the opener does not ask the scroll box to show the "
    "row, so the drill must FAIL where it checks that the Online services control is inside the settings view. no_move -- the "
    "opener makes no cursor move, so the drill must FAIL where it checks that the settings description panel reads the row's "
    "description.")
