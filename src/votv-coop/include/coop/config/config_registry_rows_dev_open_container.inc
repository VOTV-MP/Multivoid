// coop/config/config_registry_rows_dev_open_container.inc -- the [dev] rows of what an open container holds
// (coop/interactables/garbage_bin_sync): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc at
// its end, so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(open_container_off, "open_container_off", "dev", false, "VOTVCOOP_OPEN_CONTAINER_OFF",
    "Developer red arm of the open container drill (BOTH peers): never set. Only the garbage container's contents are the "
    "host's, as before: the others run their own brain on a client, and the drill must say FAIL.")
CFG_ENUM(open_container_drill, "open_container_drill", "dev", "off", "off|run|join", "VOTVCOOP_OPEN_CONTAINER_DRILL",
    "Drill (BOTH peers): the host drops a patty into one of each open container, moves the containers by 1 m, and slot 1 "
    "says which of its copies hold their patty and carried it along. run: with slot 1 in. join: glued before slot 1 is in. "
    "The host says `rig: VERDICT open_container PASS|FAIL|INVALID`; a bound says INVALID. Red open_container_off. Lines "
    "tagged [OC-DRILL].")
