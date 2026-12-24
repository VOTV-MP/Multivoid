// coop/config/config_registry_rows_dev_easter.inc -- the [dev] rows of the Easter event (coop/world/easter_sync): the
// drill and its red arm. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(easter_sync_off, "easter_sync_off", "dev", false, "VOTVCOOP_EASTER_SYNC_OFF",
    "Developer red arm of the Easter drill (BOTH peers): never set. Every machine runs its own Easter event, as before, "
    "and the drill must say FAIL (coop/world/easter_sync).")
CFG_ENUM(easter_drill, "easter_drill", "dev", "off", "off|run|join|rocket", "VOTVCOOP_EASTER_DRILL",
    "Drill (BOTH peers): the Easter event is one event. run: slot 1 hears out the host's bunny, gives it its last egg and "
    "hears its goodbye. join: the bunny's first talk ended before slot 1 came, then an eaten egg brings the angry bunny. "
    "rocket: the host's zone launches its bunny. The host says `rig: VERDICT easter PASS|FAIL|INVALID`; a bound says "
    "INVALID. The achievement is never given. Red easter_sync_off. Lines tagged [EASTER-DRILL].")
