// coop/config/config_registry_rows_dev_floppy.inc -- the [dev] rows of the floppy box's first sight
// (coop/interactables/floppybox_sync): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end,
// so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(floppybox_fill_off, "floppybox_fill_off", "dev", false, "VOTVCOOP_FLOPPYBOX_FILL_OFF",
    "Developer red arm of the floppy fill drill (host): never set. A box that is full when the host first sees it is not "
    "sent, as before, and the drill must say FAIL (coop/interactables/floppybox_sync).")
CFG_ENUM(floppy_fill_drill, "floppy_fill_drill", "dev", "off", "off|run", "VOTVCOOP_FLOPPY_FILL_DRILL",
    "Drill (the host and slot 1): a floppy box full at the host's first sight shows its discs to a client. The host makes a "
    "box and puts two discs in it in one tick; slot 1 reads its copy. The host says `rig: VERDICT floppyfill "
    "PASS|FAIL|INVALID`: PASS when the copy holds the same two; a bound says INVALID. Red floppybox_fill_off. Lines tagged "
    "[FLOPPYFILL-DRILL].")
