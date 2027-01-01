// coop/config/config_registry_rows_dev_dropper.inc -- the [dev] rows of the Halloween horde's saucer
// (coop/world/alien_dropper_sync): the drill and its red arms. Included by config_registry_rows_dev_siblings.inc, so each row
// keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(dropper_red, "dropper_red", "dev", "off", "off|tell|join|graph|down|power|cure|rise", "VOTVCOOP_DROPPER_RED",
    "Developer red arms of the dropper drill: never set. HOST: tell sends no step, join tells a joiner nothing. CLIENT: "
    "graph lets the copy's own graph run, down, power, cure and rise each leave that step undone. The drill must say FAIL "
    "(coop/dev/dropper_red).")
CFG_ENUM(dropper_drill, "dropper_drill", "dev", "off", "off|run|join|return", "VOTVCOOP_DROPPER_DRILL",
    "Drill (EVERY peer): the horde's saucer is one, the host's, and helps every player. run: slot 1's copy comes down, says "
    "the hints, heals slot 1, takes its bleeding and rises. join: slot 2 comes in after the power. return: slot 1 leaves "
    "after the second hint and comes back after the power (the rig sets VOTVCOOP_DROPPER_REJOIN for the returned process). "
    "The host says `rig: VERDICT dropper PASS|FAIL|INVALID`; a bound says INVALID. Reds dropper_red, and births_red=brings "
    "for the save's own saucer. Lines tagged [DROPPER-DRILL].")
