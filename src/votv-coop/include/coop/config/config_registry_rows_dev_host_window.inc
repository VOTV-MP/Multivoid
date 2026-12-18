// coop/config/config_registry_rows_dev_host_window.inc -- the [dev] row of the hosting window's drill
// (coop/dev/host_window_drill.h). Included by config_registry_rows_dev_siblings.inc at its end, as
// _dev_save_backups.inc is, so the row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(host_window_drill, "host_window_drill", "dev", "off",
    "off|green|red_row_shift|red_preview|rules_existing|rules_new|red_rules_write_off|red_rules_field|mode_boot_1|"
    "mode_boot_4|mode_boot_5|mode_boot_6|mode_boot_7|mode_click|red_mode_story|red_mode_map_off|settings_click",
    "VOTVCOOP_HOST_WINDOW_DRILL",
    "Drill (solo, at the main menu, native browser on, drill_cursor on, browser_autoopen and host_window_autoopen off, "
    "at least one save on disk that stores a screenshot, else INVALID): opens the native browser and then the hosting window as the "
    "browser's Host button does, scrolls the first such save's row into view and clicks it with posted mouse messages, "
    "and judges that the click chose that save, that the window's preview image holds a texture of the size the "
    "screenshot's header names, and that a click on a backup row of it makes that backup what Next hosts; then presses "
    "Next to open step two (nothing is hosted), Back out of it and Back out of the window. It captures the game window "
    "at the browser, the hosting window with the save chosen and step two, as coop-screenshots/host_window_<screen>.png. "
    "'red_row_shift' (developer red arm, never set) aims the click one row above the picked row, and the drill must say "
    "FAIL; 'red_preview' (the same) makes the window drop the screenshot's bytes instead of importing them, so the "
    "preview image holds no texture, and the drill must say FAIL. 'rig: VERDICT host-window'. "
    "'rules_existing' chooses a save (the first listed one when none stores a screenshot), flips one bool rule and "
    "changes 'difficulty' in the World rules tab, presses Direct and Next, hides the session from the server browser "
    "and presses Host; it judges that the save file differed from the original in its rules only, and, at 'rig: READY "
    "hosting', that the live rules, the difficulty in force and the one the gamemode latched equal what was set, then "
    "puts the save back as it was. 'rules_new' does the same on New game with one bool rule and deletes the new save "
    "afterwards. 'red_rules_write_off' (developer red arm) skips the write of the rules into the save's file and "
    "'red_rules_field' (the same) has the writer also move the save's Points; each must end FAIL. 'rig: VERDICT "
    "host-window-rules'. 'mode_boot_1', '_5', '_6' and '_7' host a New game in Infinite, Halloween, Ambient or Solar: the "
    "mode is set in the window without a click (a mode the game keeps locked must still prove its boot), the world is "
    "named 'zcoop_mode_drill', and at 'rig: READY hosting' the mode the live world runs under must be the one set; the "
    "slot is deleted at every exit unless host_window_drill_keep_slot is on. 'mode_click' does the same with the first pill the game offers and lets be chosen "
    "that is not Story, pressed with a posted click (INVALID when there is none). 'red_mode_story' (developer red arm) "
    "makes Next hand on Story whatever was chosen, and must end FAIL. 'mode_boot_4' hosts a Sandbox world on the map "
    "host_window_drill_sandbox_map names in the game's list (flatgrass unless set, which is not the default) and judges that the "
    "level the world opened on is that map; "
    "'red_mode_map_off' (developer red arm) leaves the map out of the new save, and must end FAIL. 'rig: VERDICT "
    "host-window-mode'. 'settings_click' hosts a New game on the default mode and, on the session settings window, presses "
    "the row that hides the session from the server browser and then Host with posted clicks: FAIL the moment a click "
    "has been handled and its effect is missing, PASS at 'rig: READY hosting' when the session is not listed (needs "
    "drill_cursor=1). The arms host DIRECT and unlisted: nothing leaves the machine.")
CFG_FLAG(host_settings_bind_off, "host_settings_bind_off", "dev", false, "VOTVCOOP_HOST_SETTINGS_BIND_OFF",
    "The host_window_drill's red arm for 'settings_click': the session settings window's Back and Host buttons and its "
    "selector rows are built without catching their clicks and hovers, so the posted click on the hiding row changes "
    "nothing and the drill says FAIL.")
CFG_FLAG(host_window_bind_off, "host_window_bind_off", "dev", false, "VOTVCOOP_HOST_WINDOW_BIND_OFF",
    "The host_window_drill's red arm for every arm that clicks the hosting window (step one): its Back and Next buttons, "
    "world rows, backup rows, connection cards, mode pills, map row, rules tabs, reset button and rules rows are built "
    "without catching their clicks and hovers, so the first posted click changes nothing and the drill says FAIL (run "
    "'green' with it, and drill_cursor on).")
CFG_INT(host_window_drill_sandbox_map, "host_window_drill_sandbox_map", "dev", -1, -1, 63,
    "VOTVCOOP_HOST_WINDOW_DRILL_SANDBOX_MAP",
    "Drill option (with host_window_drill mode_boot_4 or red_mode_map_off): the index, in the game's list of Sandbox maps "
    "(lib_getFunc_C::getSandboxMaps, 0 the default map), of the map the new world is given and must open on. -1, the "
    "default, is the map named flatgrass, found in the list by name; an index past the end of the list, or no such name, "
    "ends the run INVALID.")
CFG_FLAG(host_window_drill_keep_slot, "host_window_drill_keep_slot", "dev", false,
    "VOTVCOOP_HOST_WINDOW_DRILL_KEEP_SLOT",
    "Drill option (with a host_window_drill mode arm): the arm leaves the world it hosted on disk when it ends, in "
    "place of deleting its slot, and says 'host_window_drill: kept slot' with the slot's name, so a second run can join "
    "that world. Off, the default, deletes the slot at every exit as before. A kept slot is deleted by the next mode arm "
    "that starts with the option off, or with it on, before it hosts its own.")
