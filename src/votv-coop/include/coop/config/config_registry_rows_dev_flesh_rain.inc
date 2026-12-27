// coop/config/config_registry_rows_dev_flesh_rain.inc -- the [dev] rows of the host's flesh rain (coop/world/flesh_rain_sync):
// its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(flesh_rain_off, "flesh_rain_off", "dev", false, "VOTVCOOP_FLESH_RAIN_OFF",
    "Developer red arm of the flesh rain drill, set on every peer: never set. Each machine's flesh rain is its own roll and "
    "falls about its own player alone, as before: the drill must say FAIL.")
CFG_ENUM(flesh_rain_drill, "flesh_rain_drill", "dev", "off", "off|run", "VOTVCOOP_FLESH_RAIN_DRILL",
    "Drill (every peer, three players): the host's flesh rain falls on every player. The host sends slot 1 400 m off "
    "and begins a rain as the day cycle does. Slot 1 must have clumps within 150 m of it and the intro, and its own game's rain "
    "must be refused; slot 2, joining beside the host during the rain, must have both. The host says `rig: VERDICT flesh_rain "
    "PASS|FAIL|INVALID`; a bound passing says INVALID. Red flesh_rain_off. Lines tagged [RAIN-DRILL].")
