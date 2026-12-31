// coop/config/config_registry_rows_dev_own_roll.inc -- the [dev] row of the drill of what each world once rolled for itself
// (coop/dev/own_roll_drill). Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(own_roll_drill, "own_roll_drill", "dev", "off", "off|run", "VOTVCOOP_OWN_ROLL_DRILL",
    "Drill (BOTH peers): what each world once rolled for itself is the host's alone. Each peer bears a green fire; the "
    "host bears a creature and puts its fire out; slot 1 must lose its fire, hold one stone and the creature's copy, and "
    "count a refused roll of its own. The host says `rig: VERDICT ownroll PASS|FAIL|INVALID`; a bound passing says "
    "INVALID. Lines tagged [OWNROLL-DRILL].")
