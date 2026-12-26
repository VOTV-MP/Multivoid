// coop/config/config_registry_rows_dev_sat_box.inc -- the [dev] rows of the box before a SAT console
// (coop/interactables/sat_console_box, coop/dev/sat_box_drill). Included by config_registry_rows_dev_siblings.inc at its
// end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(sat_box_drill, "sat_box_drill", "dev", false, "VOTVCOOP_SAT_BOX_DRILL",
    "Drill (every peer): the host's terminal is given a name no console has, then the client in slot 1 is put before a SAT "
    "console. The host's terminal must keep its name, and slot 1's must show the console it stands at. The host judges, "
    "ending on rig: VERDICT sat_box. Its red is sat_box_off=1, which must FAIL.")
CFG_FLAG(sat_box_off, "sat_box_off", "dev", false, "VOTVCOOP_SAT_BOX_OFF",
    "Developer red arm of the SAT box drill: another player's step into a console's box renames this machine's terminal, as "
    "before, and this player's own does not move the console shown, so the drill must FAIL.")
