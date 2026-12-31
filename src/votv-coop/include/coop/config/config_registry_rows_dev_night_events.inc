// coop/config/config_registry_rows_dev_night_events.inc -- the [dev] row of the red door's and the gray boars' drill
// (coop/dev/night_events_drill). Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(night_events_drill, "night_events_drill", "dev", "off", "off|run", "VOTVCOOP_NIGHT_EVENTS_DRILL",
    "Drill (BOTH peers): the red door and the gray boars are the host's. The host opens the door at a new place and stands a "
    "boar; slot 1 must show the door there and open, as many boars, and a refused mind of its boar's copy. The host says "
    "`rig: VERDICT night PASS|FAIL|INVALID`; a bound passing says INVALID. Lines tagged [NIGHT-DRILL].")
