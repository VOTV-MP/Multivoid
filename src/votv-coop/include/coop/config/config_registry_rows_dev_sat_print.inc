// coop/config/config_registry_rows_dev_sat_print.inc -- the [dev] rows of the SAT console lines that only print
// (coop/interactables/sat_console_table, coop/dev/sat_print_drill). Included by config_registry_rows_dev_siblings.inc at
// its end. The entry forms are config_registry_rows.inc's.

CFG_STRING(sat_print_drill, "sat_print_drill", "dev", "", "VOTVCOOP_SAT_PRINT_DRILL", false,
    "Drill (every peer, three of them): client -- the player in slot 1 types a line no command names, `debug help` and a "
    "command of its own at a SAT console, and slot 2, whose terminal shows that console, must read the first two and not the "
    "third. host -- the host's player types them. Slot 2 reads once the answer to a last line, `time`, is there. The host "
    "judges, ending on rig: VERDICT sat_print. Its red is sat_print_off=1, which must FAIL.")
CFG_FLAG(sat_print_off, "sat_print_off", "dev", false, "VOTVCOOP_SAT_PRINT_OFF",
    "Developer red arm of the SAT print drill: a console line that only prints runs on its typist's terminal, as before, so no "
    "other player at that console reads it and the drill must FAIL.")
