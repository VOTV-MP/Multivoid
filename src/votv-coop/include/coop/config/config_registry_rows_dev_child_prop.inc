// coop/config/config_registry_rows_dev_child_prop.inc -- the [dev] rows of a level building's own props
// (coop/props/child_prop_break): the drill and its red arms. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(child_prop_break_off, "child_prop_break_off", "dev", false, "VOTVCOOP_CHILD_PROP_BREAK_OFF",
    "Developer red arm of the child prop drill, set on every peer: never set. The host tells no one of a bunkhouse door's break "
    "and a client's swing at one is lost, as before: the drill must say FAIL.")
CFG_FLAG(child_prop_swing_ask_off, "child_prop_swing_ask_off", "dev", false, "VOTVCOOP_CHILD_PROP_SWING_ASK_OFF",
    "Developer red arm of child_prop_drill=run, set on every peer: never set. A client's swing at a bunkhouse door asks the host "
    "nothing; the drill's own far ask still goes. The second door stands after the swings: the drill must say FAIL.")
CFG_FLAG(child_prop_alone_wipe,"child_prop_alone_wipe", "dev", false, "VOTVCOOP_CHILD_PROP_ALONE_WIPE",
    "Red switch of child_prop_drill=alone (the HOST): the drill empties the broken list when its last client leaves, so the "
    "rejoiner is told nothing of the door broken before that and must FAIL. host_alone_wipe does not reach this list.")
CFG_ENUM(child_prop_drill, "child_prop_drill", "dev", "off", "off|run|fire|alone", "VOTVCOOP_CHILD_PROP_DRILL",
    "Drill (every peer): bunkhouse doors break on every machine. run (three players): the host breaks one before slot 2 joins, "
    "slot 1 must lose it live and slot 2 at its join; a swing slot 1 asks from far off must be refused as out of reach; slot 1 walks to a second "
    "door and breaks it with a crowbar, and every peer must lose it. fire (two): the host burns one with its own fireDamage and "
    "the client must lose it. alone (two, with the rig's --rejoin, VOTVCOOP_CHILD_PROP_DRILL_REJOIN=1 for life 2): one breaks "
    "with the client there and one while the host is alone, and the rejoiner must show neither. Each reading also wants the "
    "loose doors to match the host's. The host says `rig: VERDICT child_prop PASS|FAIL|INVALID`; a bound says INVALID. Red "
    "child_prop_break_off (run, fire), child_prop_swing_ask_off (run), child_prop_alone_wipe (alone). Lines tagged "
    "[CHILD-DRILL].")
