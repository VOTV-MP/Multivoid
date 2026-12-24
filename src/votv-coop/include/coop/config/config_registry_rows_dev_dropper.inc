// coop/config/config_registry_rows_dev_dropper.inc -- the [dev] rows of the Halloween horde's saucer
// (coop/world/alien_dropper_sync): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc, so each row
// keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(dropper_sync_off, "dropper_sync_off", "dev", false, "VOTVCOOP_DROPPER_SYNC_OFF",
    "Developer red arm of the dropper drill (HOST): never set. The host tells no step of its alien dropper, so a client's "
    "copy hangs in the sky and helps nobody, and the drill must say FAIL (coop/world/alien_dropper_sync).")
CFG_ENUM(dropper_drill, "dropper_drill", "dev", "off", "off|run|join", "VOTVCOOP_DROPPER_DRILL",
    "Drill (EVERY peer): the horde's saucer is one, the host's, and helps every player. run: slot 1's copy comes down, says "
    "the hints, heals slot 1, takes its bleeding and rises. join: slot 2 comes in after the power. The host says "
    "`rig: VERDICT dropper PASS|FAIL|INVALID`; a bound says INVALID. Red dropper_sync_off. Lines tagged [DROPPER-DRILL].")
