// coop/config/config_registry_rows_dev_switch.inc -- the [dev] rows of the light and hot plate switch drill
// (coop/props/prop_switch_sync): its arms and its reds. Included by config_registry_rows_dev_siblings.inc after the
// placed radio and TV rows, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(switch_drill, "switch_drill", "dev", "off", "off|press|refuse|record|join|smoke", "VOTVCOOP_SWITCH_DRILL",
    "Drill, a light's and the hot plate's switch; set on BOTH peers, with VOTVCOOP_CAN_DIR on both. press: the host "
    "drops a desk lamp, a floor lamp, a wall light, a spotlight head, a hot plate, a beacon and a spotlight tripod by "
    "the game's own spawn; the client walks to each with the director and presses its switch by the prop's own verb "
    "(the action menu's number, the tripod head's \"use\", the plate's switch and then its heat level). A press is "
    "refused on the client's copy and asked of the host: after each the host must have switched its own copy once and "
    "the client's copy must read the host's state, and a lamp whose own action clicks (floor lamp, wall light, "
    "spotlight head and tripod) must have played one click on the host and one on the client, a lamp that does not "
    "none: rig: VERDICT switch PASS|FAIL|INVALID. A press whose own verb does "
    "not reach the prop's switch is INVALID, with its class named. refuse: the host drops a lamp beside itself and "
    "the client walks 15 m or more away from it with the director, sets its own copy of the lamp on and sends a "
    "PropSwitchIntent for it; the host must refuse it (out of reach), leave its own copy off and answer, and the "
    "client's copy must read off again: rig: VERDICT switch-refuse PASS|FAIL|INVALID. record: the host drops a desk "
    "lamp; the client writes its copy's switch on and publishes the copy's save record, as a drop does; the lane owns "
    "that bit, so the host's lamp must read off when the record lands and no state of it be sent: rig: VERDICT "
    "switch-record PASS|FAIL|INVALID. join: with the rig's --rejoin, the host drops the seven props off, the client "
    "leaves, and once the returning client's world is cut the host switches them on; at the client's ready edge "
    "(second life: VOTVCOOP_SWITCH_DRILL_REJOIN=1) the host must have sent the switches and each copy must read the "
    "host's state, and the rejoined client must have played no click for them: rig: VERDICT switch-join "
    "PASS|FAIL|INVALID. Reds: prop_switch_host_refuse and prop_switch_click_off (on the client) for press, "
    "prop_switch_reach_off for refuse, fieldmask_off for record (the keep of owned fields turned off), "
    "prop_switch_snapshot_off for join. smoke: the host drops a smoke detector and sounds it; the client reads it on, its own "
    "fire check is cancelled and counted, its silence press turns it off on every peer, a forged ask to sound it is "
    "refused and answered with the host's state, and a silence on a quiet detector is answered and not refused: rig: "
    "VERDICT switch-smoke PASS|FAIL|INVALID; red switch_offonly_off. It MUTATES the world (props are dropped). Run it on a fresh host world.")
    "prop_switch_snapshot_off and prop_switch_click_in_join (on the client) for join. It MUTATES the world (props are dropped). Run it on a fresh host world.")
CFG_FLAG(prop_switch_host_refuse, "prop_switch_host_refuse", "dev", false, "VOTVCOOP_PROP_SWITCH_HOST_REFUSE",
    "Developer red arm of the switch drill (switch_drill=press on both peers); the host. 1 refuses every "
    "PropSwitchIntent, so a client's press never switches the host's copy and is answered with the host's state: the "
    "drill must FAIL at the first press. 0 = the host judges the ask and switches its copy, as designed.")
CFG_FLAG(prop_switch_reach_off, "prop_switch_reach_off", "dev", false, "VOTVCOOP_PROP_SWITCH_REACH_OFF",
    "Developer red arm of the switch drill (switch_drill=refuse on both peers); the host. 1 does not measure the "
    "sender's reach of the prop, so the forged ask from far away is taken and the host's lamp is switched: the drill must "
    "FAIL. 0 = a sender out of reach is refused and answered, as designed.")
CFG_FLAG(prop_switch_snapshot_off, "prop_switch_snapshot_off", "dev", false, "VOTVCOOP_PROP_SWITCH_SNAPSHOT_OFF",
    "Developer red arm of the switch drill (switch_drill=join on both peers); the host. 1 sends a joiner no switch at "
    "its ready edge, so the drill must FAIL at the edge. 0 = every switched prop's state goes to the joiner, as "
    "designed.")
CFG_FLAG(switch_offonly_off, "switch_offonly_off", "dev", false, "VOTVCOOP_SWITCH_OFFONLY_OFF",
    "Developer red arm of the switch drill (switch_drill=smoke on both peers); the host. 1 lets a client's ask sound the "
    "smoke detector, so the forged ask switches the host's detector on and the drill must FAIL there. 0 = a client may "
    "only ask it off, as designed.")
CFG_FLAG(prop_switch_click_off, "prop_switch_click_off", "dev", false, "VOTVCOOP_PROP_SWITCH_CLICK_OFF",
    "Developer red arm of the switch drill (switch_drill=press on both peers); the peer it is set on. 1 plays no click "
    "for a press another player made, on the host's copy for a client's ask and on a client's copy for the host's "
    "state, so the drill must FAIL at the first press of a lamp that clicks. 0 = the click is played, as designed.")
CFG_FLAG(prop_switch_click_in_join, "prop_switch_click_in_join", "dev", false, "VOTVCOOP_PROP_SWITCH_CLICK_IN_JOIN",
    "Developer red arm of the switch drill (switch_drill=join on both peers); the client. 1 clicks for a state taken "
    "inside the join's reconcile window too, so the rejoined client plays a click for each lamp the host switched on "
    "while it was away and the drill must FAIL. 0 = a joiner's states click nothing, as designed.")
