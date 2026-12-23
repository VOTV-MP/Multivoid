// coop/config/config_registry_rows_dev_menu_key.inc -- the [dev] rows of the menu key drill in the main menu
// (coop/dev/menu_key_drill.h): the drill and its red. Included by config_registry_rows_dev_siblings.inc at its end. The entry
// forms are config_registry_rows.inc's.

CFG_ENUM(menu_key_drill, "menu_key_drill", "dev", "off", "off|on", "VOTVCOOP_MENU_KEY_DRILL",
    "Drill, solo at the main menu (`rig: VERDICT menu-key PASS|FAIL|INVALID`): the menu key opens and closes the server "
    "browser from the bare menu, changes nothing under a dialog of the mod and opens nothing on the game's Settings page. Runs with the "
    "Join a game line shown or hidden, and PASS says which.")
CFG_ENUM(menu_key_drill_red, "menu_key_drill_red", "dev", "off", "off|over_dialog", "VOTVCOOP_MENU_KEY_DRILL_RED",
    "The red of menu_key_drill. over_dialog: a press of the menu key goes on past a dialog of the mod. It must FAIL.")
