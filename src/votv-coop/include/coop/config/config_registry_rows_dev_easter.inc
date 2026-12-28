// coop/config/config_registry_rows_dev_easter.inc -- the [dev] rows of the Easter event (coop/world/easter_sync): the
// drill and its red arms. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(easter_red, "easter_red", "dev", "off", "off|tell|join|ask|keep|rows|rocket|hide", "VOTVCOOP_EASTER_RED",
    "Developer red arms of the Easter drill: never set. HOST: tell sends no step, join tells a joiner nothing. CLIENT: ask "
    "asks the host for nothing, keep leaves a taken egg in the hand, rows lets its own zone, egg places and bunnies lay and "
    "shoot, rocket and hide each leave that step unshown. The drill must say FAIL (coop/dev/easter_red).")
CFG_ENUM(easter_drill, "easter_drill", "dev", "off", "off|run|join|rocket", "VOTVCOOP_EASTER_DRILL",
    "Drill (EVERY peer): the Easter event is one event. run: slot 1 hears out the host's bunny, gives it the last egg from "
    "its hand and hears its goodbye. join: the bunny's first talk ended before slot 2 came, then an eaten egg brings the "
    "angry bunny. rocket: the host's zone launches its bunny. The host says `rig: VERDICT easter PASS|FAIL|INVALID`; a bound "
    "says INVALID. The achievement is never given. Reds easter_red, and births_red. Lines tagged [EASTER-DRILL].")
