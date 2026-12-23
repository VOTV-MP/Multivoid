// coop/config/config_registry_rows_dev_visit.inc -- the [dev] rows of the main desk's visitors (coop/world/screen_visit_sync):
// the drill and its red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(screen_visit_off, "screen_visit_off", "dev", false, "VOTVCOOP_SCREEN_VISIT_OFF",
    "Developer red arm of the visitors drill, set on every peer: never set. The TARDIS and the toilet's Duende stand on the "
    "host alone, as before: the drill must say FAIL.")
CFG_ENUM(screen_visit_drill, "screen_visit_drill", "dev", "off", "off|run", "VOTVCOOP_SCREEN_VISIT_DRILL",
    "Drill (every peer, three players): the main desk's visitors reach every player. Before slot 2 joins the host mints the "
    "TARDIS at the desk's own spot and a Duende on the base toilet: both must stand on slot 1, and on slot 2 at its join. Slot 1 "
    "is then sent into the TARDIS: the host's must leave, and with it every client's. The host says `rig: VERDICT "
    "screen_visit PASS|FAIL|INVALID`; a bound passing says INVALID. Red screen_visit_off. Lines tagged [VISIT-DRILL].")
