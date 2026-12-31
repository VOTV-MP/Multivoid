// coop/config/config_registry_rows_dev_charger.inc -- the [dev] rows of the battery charger drill (coop/props/
// prop_act_charger): the drill, the guest's second life and the red arms. Included by
// config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(charger_drill, "charger_drill", "dev", false, "VOTVCOOP_CHARGER_DRILL",
    "Drill, one battery charger for two players (the put and take family of prop_act); set on BOTH peers. The guest walks "
    "to the host, the host sets a charger with no cord between them, and each battery is spawned when a step needs one: "
    "the host puts one, the guest takes it and the host presses the emptied slot, the guest is given one and puts it, the "
    "guest's commit is held while the host presses the slot it was granted, and the guest leaves and comes back to a put "
    "it missed. The drill's batteries are counted at every step. Ends on rig: VERDICT charger PASS|FAIL|INVALID. Run with "
    "--rejoin --rejoin-marker \"[CHARGER] guest: life 1 is over\" --rejoin-env VOTVCOOP_CHARGER_DRILL_LIFE=2, on a fresh "
    "host world: it MUTATES it.")
CFG_INT(charger_drill_life, "charger_drill_life", "dev", 1, 1, 2, "VOTVCOOP_CHARGER_DRILL_LIFE",
    "Knob of the battery charger drill (charger_drill): the guest's life. 2 is the guest that came back after the rejoin; "
    "it reports what its copy of the charger holds and walks nowhere. 1 = the first join.")
CFG_ENUM(charger_red, "charger_red", "dev", "off", "off|noask|nohostpre", "VOTVCOOP_CHARGER_RED",
    "Developer red arms of the battery charger drill (charger_drill). noask (the guest) lets its put and take run on its "
    "own copy instead of asking the host, so the drill must FAIL at step 2 with two batteries where one is. nohostpre (the "
    "host) does not cancel the host's own press on a charger a guest holds reserved, so the drill must FAIL at step 4 with "
    "one battery too many. off = as designed.")
