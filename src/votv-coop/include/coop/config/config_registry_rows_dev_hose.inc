// coop/config/config_registry_rows_dev_hose.inc -- the [dev] row of the garden hose drill: its red arms. Included by
// config_registry_rows.inc after the farm rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(ground_hose_red, "ground_hose_red", "dev", "off", "off|no_state|no_intent|no_join|no_judge", "VOTVCOOP_GROUND_HOSE_RED",
    "Developer red arm of the garden hose drill (VOTVCOOP_RUN_GROUND_HOSE, with VOTVCOOP_CAN_DIR on both peers): never "
    "set. no_state (set on the HOST): the host sends no GroundHoseState, so a client never lays the host's hose and the "
    "drill's first leg says 'rig: VERDICT ground-hose FAIL'. no_intent (set on the CLIENT): the client sends no "
    "GroundHoseIntent, so the host never lays the client's hose and the drill's client-hose leg says FAIL. no_join (set on "
    "the HOST): a joining client is sent none of the hoses laid before it came. no_judge (set on the HOST): the host's checks "
    "of a client's route and removal all pass, so a forged route is laid; the sent and attempted counts show what it let in.")
