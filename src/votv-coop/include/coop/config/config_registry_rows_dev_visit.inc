// coop/config/config_registry_rows_dev_visit.inc -- the [dev] rows of the main desk's visitors (coop/world/screen_visit_sync):
// the drill and its red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(screen_visit_off, "screen_visit_off", "dev", false, "VOTVCOOP_SCREEN_VISIT_OFF",
    "Developer red arm of the visitors drill, set on every peer: never set. The TARDIS and the toilet's Duende stand on the "
    "host alone, as before: the drill must say FAIL.")
CFG_FLAG(screen_visit_sphere_off, "screen_visit_sphere_off", "dev", false, "VOTVCOOP_SCREEN_VISIT_SPHERE_OFF",
    "Developer red arm of the visitors drill, set on every peer: never set. A client's TARDIS keeps its own sphere, so it leaves "
    "when a player enters it, without the host's word: the drill must say FAIL.")
CFG_ENUM(screen_visit_drill, "screen_visit_drill", "dev", "off", "off|run", "VOTVCOOP_SCREEN_VISIT_DRILL",
    "Drill (every peer, three players): the main desk's visitors reach every player. Before slot 2 joins the host mints the "
    "TARDIS at the desk's own spot and a Duende on the base toilet: both must stand on slot 1, and on slot 2 at its join. Slot 1 "
    "is then walked into the TARDIS's sphere by the bot director: its own sphere must be refused, the host's TARDIS must leave, "
    "and each client's only at its word. The host says `rig: VERDICT screen_visit PASS|FAIL|INVALID`; a bound passing says "
    "INVALID. Reds screen_visit_off and screen_visit_sphere_off. Lines tagged [VISIT-DRILL].")
