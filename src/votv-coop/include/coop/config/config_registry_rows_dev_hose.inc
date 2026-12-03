// coop/config/config_registry_rows_dev_hose.inc -- the [dev] row of the garden hose drill: its red arms. Included by
// config_registry_rows.inc after the farm rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(ground_hose_red, "ground_hose_red", "dev", "off", "off|no_state|no_intent|no_join|no_judge", "VOTVCOOP_GROUND_HOSE_RED",
    "Developer red arm of the garden hose drill (VOTVCOOP_RUN_GROUND_HOSE, with VOTVCOOP_CAN_DIR on both peers): never "
    "set. Each arm is its own run and its verdict line names it. no_state (set on the HOST, the green chain): the host sends "
    "no GroundHoseState, so a client never lays the host's hose and the client says 'rig: VERDICT ground-hose FAIL' at the "
    "first leg. no_intent (set on the CLIENT, the green chain): the client sends no GroundHoseIntent, so the host never lays "
    "the client's hose and the host says FAIL at the client-hose leg. no_join (set on the HOST, with "
    "VOTVCOOP_GROUND_HOSE_REJOIN=1): a joining client is sent none of the hoses laid before it came, and the rejoined life "
    "says FAIL. no_judge (set on the HOST, with VOTVCOOP_GROUND_HOSE_FORGE=1): the host's checks of a client's route and "
    "removal all pass, so the forged routes are laid and the host says FAIL; the sent and attempted counts show what it let in.")
