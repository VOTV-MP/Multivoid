// coop/config/config_registry_rows_dev_self_end.inc -- the [dev] row of the drill of the props that end themselves
// (coop/dev/self_end_drill). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(self_end_drill, "self_end_drill", "dev", "off", "off|run|reds|alone|join_armed", "VOTVCOOP_SELF_END_DRILL",
    "Developer drill (every peer) of the props that end themselves: the flare grenade, the lithium, the comet, the "
    "landmine and the impostor. run is a host and a guest, each leg judged on events and counts; reds breaks one half "
    "per leg and each leg must fail on its own line; alone is a host with no guest; join_armed is a third player "
    "joining while the guest stands on a mine. A guard keeps the players alive and every achievement is cancelled. "
    "The host says 'rig: VERDICT self-end PASS|FAIL|INVALID'.")
