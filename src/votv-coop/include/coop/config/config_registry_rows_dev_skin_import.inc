// coop/config/config_registry_rows_dev_skin_import.inc -- the [dev] row of the skin import drill
// (coop/dev/skin_import_drill.h) and of its red arms (coop/dev/skin_import_red.h), included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(skin_import_drill, "skin_import_drill", "dev", "off", "off|on|keep_old|no_held|blind_delete|no_news|no_order",
    "VOTVCOOP_SKIN_IMPORT_DRILL",
    "Drill of a model file made into a skin of the player's folder, at the main menu. on: import, import again, wear and "
    "draw the whole figure, rename, remove a broken file, a swapped one and a worn skin, a worn file gone, two renames "
    "that trade titles. The others are "
    "its reds, honoured only in a process the test rig started. keep_old: a rename leaves the old file. no_held: the same "
    "bytes are written again. blind_delete: a file is removed without being hashed again. no_news: the library never says "
    "its list changed. no_order: orders run beside each other and a rename does not look for its new file, so the two "
    "renames leave no file. Verdict 'rig: VERDICT skin-import PASS|FAIL|INVALID'.")
