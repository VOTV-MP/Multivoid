// coop/config/config_registry_rows_dev_keys.inc -- the [dev] rows of the keys drill (coop/dev/keys_drill.h): the drill and its
// reds. Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(keys_drill, "keys_drill", "dev", "off", "off|world|menu", "VOTVCOOP_KEYS_DRILL",
    "Drill of the mod's rebindable keys (`rig: VERDICT keys-drill PASS|FAIL|INVALID`). world, on a hosting player with "
    "drill_cursor=1: the cheat menu's and camera's rows of the Binds screen follow the switch, and the chat, cheat menu, "
    "camera and screenshot keys are changed there and then pressed. menu, solo at the main menu: F1 still opens and closes "
    "the server browser with the cheat menu on another key. The mod's key rows, the switch and the event binds are put back "
    "at every ending.")
CFG_ENUM(keys_drill_red, "keys_drill_red", "dev", "off", "off|take_always|rows_stay", "VOTVCOOP_KEYS_DRILL_RED",
    "The reds of keys_drill. take_always (world): the menu key is taken where a press does nothing, so the Binds screen "
    "never gets it. rows_stay (world and menu): the cheat rows stand with cheats off. Each must FAIL.")
