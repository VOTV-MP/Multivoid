// coop/config/config_registry_rows_dev_data_place.inc -- the [dev] row of the drill of the chosen folder
// (coop/dev/data_place_drill.h) and of its red arms (coop/dev/data_place_red.h), included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(data_place_drill, "data_place_drill", "dev", "off",
    "off|choose|move|moved|found|lost|lost_world|back|pictures|no_refusal|stale_value", "VOTVCOOP_DATA_PLACE_DRILL",
    "Drill of the folder of the player's files by posted clicks (drill_cursor on). choose: the rows, the window, typed "
    "paths it refuses, an order into a scratch folder and its cancel, for both sorts of file. found: a folder that holds "
    "files, the dialog, both answers. pictures: the rows, the window and that dialog in English, Russian and Chinese. "
    "move, moved, lost, lost_world, back are launches of one run that a driver starts with one record file and one "
    "scratch folder (VOTVCOOP_PLACES_FILE, VOTVCOOP_PLACE_SCRATCH): the order, the start that moved the files, the start "
    "without the folder at the menu and in a hosted world, the start with it back. stale_value is choose and no_refusal "
    "is lost, broken on purpose and honoured only in a process the test rig started. Verdict "
    "'rig: VERDICT data-place PASS|FAIL|INVALID'.")
