// coop/config/config_registry_rows_dev_prop_health.inc -- the [dev] rows of the prop health drill (a prop's health crosses, on
// coop/props/prop_act_health) and of the tape drill (the office tape's repair on the host, coop/props/prop_act_tape): their drills
// and red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(prop_health_off, "prop_health_off", "dev", false, "VOTVCOOP_PROP_HEALTH_OFF",
    "Developer red arm of the prop health drill (the HOST, or the CLIENT that authors the prop): never set. The health drain reads "
    "the marked props and sends nothing, so the other peers' copies keep the figure they had and the drill must say FAIL at its "
    "judge word (the copy reads a stale health).")
CFG_FLAG(prop_health_init_order_off, "prop_health_init_order_off", "dev", false, "VOTVCOOP_PROP_HEALTH_INIT_ORDER_OFF",
    "Developer red arm of the prop health drill's join arm (the CLIENT): never set. The watch on prop_C's loadData does not write the "
    "health the client last took back after the game's own init, so a record applied after the host's health leaves the copy at "
    "its full figure and the drill must say FAIL (the joiner reads max).")
CFG_ENUM(prop_health_drill, "prop_health_drill", "dev", "off", "off|health_host|health_client|health_join", "VOTVCOOP_PROP_HEALTH_DRILL",
    "Drill (the host and ONE client, the same value; the join arm with --rejoin and --rejoin-marker 'the client's life is ready'): a "
    "prop's health crosses, on prop_act_health. health_host: the host damages a box by the game's own impactDamage and the client's "
    "copy reads the host's health at the state engine's write: rig: VERDICT prophealth-host. health_client: the client claims the "
    "box as its syncer, damages its own copy by impactDamage, and the host's copy reads the client's health once the host took the "
    "report: prophealth-client. health_join: the host damages a box before the joiner's cut, the joiner takes the row in its "
    "snapshot, then the game's own loadData runs on its copy (a record applied after the row) and the copy still reads the host's "
    "health: prophealth-join. Reds: prop_health_off (host, client), prop_health_init_order_off (join).")
CFG_ENUM(prop_tape_drill, "prop_tape_drill", "dev", "off", "off|tape_fix|tape_fix_authored|tape_refuse_full|tape_last_use", "VOTVCOOP_PROP_TAPE_DRILL",
    "Drill (the host and ONE client, the same value): the office tape's repair is the host's, on prop_act_tape. The host spawns a beer "
    "bottle at the client's body and names it; the client takes an office tape into its hand and presses the tape's left click on it. "
    "tape_fix: the host damages the bottle, the tape repairs it, and the client judges the answer (repaired, 31 uses left), its tape's "
    "uses and every peer's health: rig: VERDICT proptape-fix. tape_fix_authored: the client claims the bottle as its syncer and damages "
    "its own copy, the tape repairs it, and the client's copy reads full health (the host's repair is told to the author too): "
    "proptape-fixauth. tape_refuse_full: the bottle is at full health and the client judges the "
    "game's hint 'The object is fine' and the unchanged tape: proptape-refuse. tape_last_use: the host seeds its count for the hold at 1 "
    "and the client judges its destroyed tape and the host's emptied mirror of its hand: proptape-last. Reds: tape_verb_off (tape_fix), prop_health_off on the host alone (tape_fix_authored).")
CFG_FLAG(tape_verb_off,"tape_verb_off", "dev", false, "VOTVCOOP_TAPE_VERB_OFF",
    "Developer red arm of the tape drill (the CLIENT): never set. A held office tape's left click is not asked of the host: the game's "
    "own body runs on the client's copy alone (its prop's health, its uses), so the host's prop stays damaged and the drill must "
    "say FAIL (the press was never asked of the host).")
