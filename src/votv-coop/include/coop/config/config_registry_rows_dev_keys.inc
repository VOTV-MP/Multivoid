// coop/config/config_registry_rows_dev_keys.inc -- the [dev] rows of the keys drill (coop/dev/keys_drill.h): the drill and its
// red. Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(keys_drill, "keys_drill", "dev", "off", "off|world|menu", "VOTVCOOP_KEYS_DRILL",
    "Drill of the mod's rebindable keys (`rig: VERDICT keys-drill PASS|FAIL|INVALID`). world, on a hosting player with "
    "drill_cursor=1: the chat, Tools window and screenshot keys are changed in the game's Binds screen and then pressed. menu, "
    "solo at the main menu: a changed menu key opens and closes the server browser. The mod's key rows and event binds are "
    "put back at every ending.")
CFG_ENUM(keys_drill_red, "keys_drill_red", "dev", "off", "off|take_always", "VOTVCOOP_KEYS_DRILL_RED",
    "The red of keys_drill world. take_always: the menu key is taken where a press does nothing, so the Binds screen never "
    "gets it. It must FAIL.")
