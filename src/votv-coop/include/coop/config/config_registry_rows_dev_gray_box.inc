// coop/config/config_registry_rows_dev_gray_box.inc -- the [dev] row of the gray cut-outs' box drill
// (coop/dev/gray_box_drill). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(gray_box_drill, "gray_box_drill", "dev", false, "VOTVCOOP_GRAY_BOX_DRILL",
    "Drill (the host and one client, set on both; MUTATES the world): the host arms the gray cut-outs' box and takes its "
    "server's upgrades off, and the client in slot 1 walks by the director into the box. PASS: the host's box ran once, the "
    "server is broken and its dish reads 0 on both. FAIL: the client stands in the box and it did not run. The host says "
    "rig: VERDICT graybox. No red.")
