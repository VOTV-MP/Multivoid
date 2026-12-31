// coop/config/config_registry_rows_dev_wisp_zap.inc -- the [dev] rows of the Thunder Wisp's zap
// (coop/creatures/wisp_zap_sync): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(wisp_zap_off, "wisp_zap_off", "dev", false, "VOTVCOOP_WISP_ZAP_OFF",
    "Developer red arm of the wisp zap drill (BOTH peers): never set. The host still counts the beams its zaps draw "
    "but sends none, and a client shows none, so it sees no beam or thunder, as before, and the drill must say FAIL "
    "(coop/creatures/wisp_zap_sync).")
CFG_ENUM(wisp_zap_drill, "wisp_zap_drill", "dev", "off", "off|run", "VOTVCOOP_WISP_ZAP_DRILL",
    "Drill (BOTH peers): the Thunder Wisp's zap is seen by every player. The host spawns four zaps 60 m over slot 1, 2 s "
    "apart, each struck at a marker 30 m over it; slot 1 counts the zaps it was told of and the beams its shown zaps "
    "drew. The host says `rig: VERDICT wispzap PASS|FAIL|INVALID`: PASS when slot 1 drew all four, FAIL when a zap "
    "never reached it; fewer than four beams on the host, or a bound, says INVALID. Red wisp_zap_off. Lines tagged "
    "[WISPZAP-DRILL].")
