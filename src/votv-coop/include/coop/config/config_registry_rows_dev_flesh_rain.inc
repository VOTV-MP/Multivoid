// coop/config/config_registry_rows_dev_flesh_rain.inc -- the [dev] rows of the host's flesh rain (coop/world/flesh_rain_sync):
// its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(flesh_rain_off, "flesh_rain_off", "dev", false, "VOTVCOOP_FLESH_RAIN_OFF",
    "Developer red arm of the flesh rain drill, set on every peer: never set. Each machine's flesh rain is its own roll and "
    "falls about its own player alone, as before: the drill must say FAIL.")
CFG_ENUM(flesh_rain_drill, "flesh_rain_drill", "dev", "off", "off|run|share", "VOTVCOOP_FLESH_RAIN_DRILL",
    "Drill (every peer, a fresh game): the host's flesh rain falls on every player. The host goes to the base's bed, far from the "
    "guests at the gate, and begins a rain as the day cycle does. run (one guest, killed and started again by the rig): the guest's "
    "rain is out of the save and the host's kept; the guest has clumps within 150 m, one intro, no rain of its own; its own "
    "game's rain is refused; with it gone the host's rain alone is left; back, it gets a rain. share (two guests): the second "
    "stands under the first's rain and gets its own only when the first leaves. The host says `rig: VERDICT flesh_rain "
    "PASS|FAIL|INVALID`; a bound passing says INVALID. Reds flesh_rain_off and flesh_rain_red. Lines tagged [RAIN-DRILL].")
CFG_ENUM(flesh_rain_red, "flesh_rain_red", "dev", "off", "off|save|lastleave|joiner|share|own", "VOTVCOOP_FLESH_RAIN_RED",
    "Developer red arms of the flesh rain drill: never set. Each token takes out one thing: save leaves a guest's rain in the "
    "save, lastleave keeps it when the last guest leaves, joiner begins none for a player who joins during a rain, share judges "
    "nobody again at a leave, own (on the guests) lets a client's own game begin its rain. The drill must say FAIL.")
