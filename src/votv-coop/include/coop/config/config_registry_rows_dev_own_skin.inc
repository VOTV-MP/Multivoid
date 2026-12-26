// coop/config/config_registry_rows_dev_own_skin.inc -- the [dev] rows of the own skin drill (coop/dev/own_skin_drill.h) and
// of its red arms (coop/dev/own_skin_red.h), included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(own_skin_drill, "own_skin_drill", "dev", "off", "off|wear|join|restart|restart2|files|menu", "VOTVCOOP_OWN_SKIN_DRILL",
    "Drill of a player's own skin files. wear (host and guest): the host picks a file in play; its body wears it, the guest sees "
    "the backup and is never sent the name, then a fall, a hurt and a forged record naming the file. join (host and guest): the "
    "host wears it from the start and the guest joins. restart, then restart2 with VOTVCOOP_RIG_NO_SEED=1 (the host alone): a "
    "second life wears it with no pick. files (the host alone): what the list shows of good, doubled, empty, large and broken "
    "files and of more than 200. menu (the main menu): the list and its pictures there, a pick and Apply. Verdict "
    "'rig: VERDICT own-skin PASS|FAIL|INVALID'.")
CFG_STRING(own_skin_dir, "own_skin_dir", "dev", "", "VOTVCOOP_OWN_SKIN_DIR", false,
    "[dev] The folder of the drills' `.mvskin` fixtures: real_sci, sci, load00..load14 and files/ (row own_skin_drill; "
    "server_skin_drill takes real_sci). A drill copies them into the skins folder under its own names and takes those out "
    "again.")
CFG_ENUM(own_skin_red, "own_skin_red", "dev", "none", "none|name|judge|pak|baker", "VOTVCOOP_OWN_SKIN_RED",
    "Developer red of the own skin drill, honoured only in a process the test rig started. name: the record names the skin "
    "file. judge: the receive check takes such a record. pak: the built pak is not deleted. baker: the picture baker waits on "
    "a skin being made instead of taking another.")
CFG_STRING(own_skin_hold, "own_skin_hold", "dev", "", "VOTVCOOP_OWN_SKIN_HOLD", false,
    "[dev] A file name in the skins folder whose skin the maker holds as being made (the own skin drill's menu arm). Honoured "
    "only in a process the test rig started.")
CFG_FLAG(own_skin_shots, "own_skin_shots", "dev", false, "VOTVCOOP_OWN_SKIN_SHOTS",
    "[dev] The own skin drill takes its window shots ('rig: SHOT-READY own_skin_<name>') in the wear and menu arms.")
