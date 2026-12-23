// coop/config/config_registry_rows_dev_carried.inc -- the [dev] rows of the carried drill (coop/dev/carried_drill): the drill
// and which life of the client this process is. Included by config_registry_rows_dev_siblings.inc at its end. The entry forms
// are config_registry_rows.inc's.

CFG_ENUM(carried_drill, "carried_drill", "dev", "off", "off|run|drift|display", "VOTVCOOP_CARRIED_DRILL",
    "Drill of the filled containers a guest carries across a rejoin (BOTH peers, a fresh host world, which it mutates; with "
    "the rig's --rejoin): the host stands a filled backpack and gem box before the client, which wears one and pockets the other, "
    "leaves and comes back, and each record must name a slot holding its own fill that no standing container shares. "
    "'rig: VERDICT carried PASS|FAIL|INVALID', said by the client (the host only INVALID, for its own fixture). drift is "
    "run with one step first: the host holds a gem box in its hand until the client has seen it, then empties the hand; the client "
    "runs with hand_skip_init_off, or the arrays do not part (INVALID). display is that step alone, no rejoin: PASS when the "
    "client's GObjStack is as long after it as before, FAIL when the display took a slot.")
CFG_ENUM(carried_drill_life, "carried_drill_life", "dev", "1", "1|2", "VOTVCOOP_CARRIED_DRILL_LIFE",
    "Which life of carried_drill's client this process is: the rig sets 2 when it restarts the client after the line "
    "'[CARRIED-DRILL] CLIENT LIFE DONE'.")
