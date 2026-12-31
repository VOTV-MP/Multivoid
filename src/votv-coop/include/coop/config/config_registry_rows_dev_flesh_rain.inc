// coop/config/config_registry_rows_dev_flesh_rain.inc -- the [dev] rows of the host's flesh rain (coop/world/flesh_rain_sync):
// its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(flesh_rain_off, "flesh_rain_off", "dev", false, "VOTVCOOP_FLESH_RAIN_OFF",
    "Developer red arm of the flesh rain drill, set on every peer: never set. Each machine's flesh rain is its own roll and "
    "falls about its own player alone, as before: the drill must say FAIL.")
CFG_ENUM(flesh_rain_drill, "flesh_rain_drill", "dev", "off", "off|run", "VOTVCOOP_FLESH_RAIN_DRILL",
    "Drill (every peer, three players, a fresh game): the host's flesh rain falls on every player. The host sends slot 1 400 m "
    "off, begins a rain as the day cycle does and goes to the base's bed. A guest's rain must be left out of the save and the "
    "host's own kept. Slot 1 must have clumps within 150 m of it and the intro, and its own game's rain must be refused; slot 2, "
    "joining during the rain far from the host, must have both. Then both guests leave, and only the host's rain may be left. "
    "The host says `rig: VERDICT flesh_rain PASS|FAIL|INVALID`; a bound passing says INVALID. Reds flesh_rain_off and "
    "flesh_rain_red. Lines tagged [RAIN-DRILL].")
CFG_ENUM(flesh_rain_red, "flesh_rain_red", "dev", "off", "off|save|lastleave|joiner", "VOTVCOOP_FLESH_RAIN_RED",
    "Developer red arms of the flesh rain drill (HOST): never set. Each token takes out one thing: save leaves a guest's rain "
    "in the save, lastleave keeps it when the last guest leaves, joiner begins none for a player who joins during a rain. The "
    "drill must say FAIL.")
