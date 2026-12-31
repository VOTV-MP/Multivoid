// coop/config/config_registry_rows_dev_open_container.inc -- the [dev] rows of what an open container holds
// (coop/interactables/garbage_bin_sync): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc at
// its end, so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(open_container_off, "open_container_off", "dev", "0", "0|1|bucket", "VOTVCOOP_OPEN_CONTAINER_OFF",
    "Developer red arms of the open container drill (BOTH peers): never set. 1: only the garbage container's contents are the "
    "host's, as before, and the others run their own brain on a client; the drill's witness does not judge under it, and "
    "the drill must FAIL at the contents. bucket: a bucket's tick alone runs on a client, and the witness must FAIL.")
CFG_FLAG(garbage_bin_place_off, "garbage_bin_place_off", "dev", false, "VOTVCOOP_GARBAGE_BIN_PLACE_OFF",
    "Developer red arm of the open container drill (a client): a copy is glued into its container where it stands, not at "
    "the host's place, so the patty brought in from 3 m off stays off. Never set.")
CFG_ENUM(open_container_drill, "open_container_drill", "dev", "off", "off|run|join", "VOTVCOOP_OPEN_CONTAINER_DRILL",
    "Drill (BOTH peers): the host drops a patty into one of each open container, one brought in from 3 m off, moves the "
    "containers by 1 m, and slot 1 says which of its copies hold their patty, over them and on the host's place. run: with "
    "slot 1 in. join: glued before slot 1 is in. "
    "The host says `rig: VERDICT open_container PASS|FAIL|INVALID`; a bound says INVALID. Slot 1 says FAIL at once when a "
    "bucket of its own ran the container's tick body (not judged under open_container_off=1). Reds "
    "open_container_off=1|bucket and garbage_bin_place_off. Lines "
    "tagged [OC-DRILL].")
