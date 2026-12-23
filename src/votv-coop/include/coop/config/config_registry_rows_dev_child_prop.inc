// coop/config/config_registry_rows_dev_child_prop.inc -- the [dev] rows of a level building's own props
// (coop/props/child_prop_break): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(child_prop_break_off, "child_prop_break_off", "dev", false, "VOTVCOOP_CHILD_PROP_BREAK_OFF",
    "Developer red arm of the child prop drill, set on every peer: never set. The host tells no one of a bunkhouse door's break "
    "and a client's swing at one is lost, as before: the drill must say FAIL.")
CFG_ENUM(child_prop_drill, "child_prop_drill", "dev", "off", "off|run", "VOTVCOOP_CHILD_PROP_DRILL",
    "Drill (every peer, three players): bunkhouse doors break on every machine. The host breaks one before slot 2 joins: slot 1 "
    "must lose it live and slot 2 at its join, each with the loose door. A swing slot 1 asks from far off must be refused. "
    "Slot 1, sent to a second door, breaks it with a crowbar through its own attack: every peer must lose that one too. The host "
    "says `rig: VERDICT child_prop PASS|FAIL|INVALID`; a bound passing says INVALID. Red child_prop_break_off. Lines "
    "tagged [CHILD-DRILL].")
