// coop/config/config_registry_rows_dev_halloween.inc -- the [dev] rows of the Halloween mode's pumpkins
// (coop/world/halloween_sync): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(halloween_sync_off, "halloween_sync_off", "dev", false, "VOTVCOOP_HALLOWEEN_SYNC_OFF",
    "Developer red arm of the Halloween drill (BOTH peers): never set. Every machine keeps, takes and counts its own "
    "pumpkins, as before, and the drill must say FAIL (coop/world/halloween_sync).")
CFG_ENUM(halloween_drill, "halloween_drill", "dev", "off", "off|run|join", "VOTVCOOP_HALLOWEEN_DRILL",
    "Drill (BOTH peers): the Halloween pumpkins are one set with one count. run: both machines' masters mint; slot 1 "
    "takes one of the host's and the host takes one. join: the host has minted and taken one before slot 1 is up. The host "
    "says `rig: VERDICT halloween PASS|FAIL|INVALID`; a bound says INVALID. Red halloween_sync_off. Lines tagged "
    "[HALLOWEEN-DRILL].")
