// coop/config/config_registry_rows_dev_switch.inc -- the [dev] rows of the light and hot plate switch drill
// (coop/props/prop_act_switch): its arms and its reds. Included by config_registry_rows_dev_siblings.inc after the
// placed radio and TV rows, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(switch_drill, "switch_drill", "dev", "off",
    "off|press|refuse|record|join|smoke|toggle|level|bindquiet|oillamp|remote|remote_other|lamps",
    "VOTVCOOP_SWITCH_DRILL",
    "Drill, a light's and the hot plate's switch; set on BOTH peers, with VOTVCOOP_CAN_DIR on both. press: the host "
    "drops a desk lamp, a floor lamp, a wall light, a spotlight head, a hot plate, a beacon, a spotlight tripod and an arir lamp by "
    "the game's own spawn; the client walks to each with the director and presses its switch by the prop's own verb "
    "(the action menu's number, the tripod head's \"use\", the plate's switch and then its heat level). A press is "
    "cancelled on the client's copy and asked of the host (the Switch family of prop_act): after each the host must "
    "have switched its own copy once, told one change, and the client's copy must read the host's state, and a lamp "
    "whose own action clicks (floor lamp, wall light, spotlight head and tripod) must have played one click on the "
    "host and one on the client, a lamp that does not none: rig: VERDICT switch PASS|FAIL|INVALID. A press whose own "
    "verb does not reach the prop's switch is INVALID, with its class named. refuse: the host drops a lamp beside "
    "itself and the client walks 15 m or more away from it with the director and forges a PropActRequest of the "
    "Switch family asking the lamp on; the host must refuse it (out of reach), grant none and leave its own copy off, "
    "and the client must be told the refusal: rig: VERDICT switch-refuse PASS|FAIL|INVALID. record: the host drops a "
    "desk lamp; the client writes its copy's switch on and publishes the copy's save record, as a drop does; the "
    "switch's state kind owns that bit, so the host's lamp must read off when the record lands and no state of it be "
    "told: rig: VERDICT switch-record PASS|FAIL|INVALID. join: with the rig's --rejoin, the host drops the seven props "
    "off, the client leaves, and once the returning client's world is cut the host switches them on; at the client's "
    "ready edge (second life: VOTVCOOP_SWITCH_DRILL_REJOIN=1) the host must have sent the switches and each copy "
    "must read the host's state, and the rejoined client must have played no click for them: rig: VERDICT "
    "switch-join PASS|FAIL|INVALID. Reds: prop_switch_host_refuse and prop_switch_click_off (on the client) for "
    "press, prop_act_reach_off for refuse, fieldmask_off for record (the keep of owned fields turned off), "
    "prop_act_snapshot_off and prop_switch_click_in_join (on the client) for join. smoke: the host drops a smoke "
    "detector and sounds it; the client reads it on, its own fire check is cancelled and counted, its silence press "
    "turns it off on every peer, a forged ask to sound it is refused, and a silence on a quiet detector is granted, "
    "answered with the host's state and not refused: rig: VERDICT switch-smoke PASS|FAIL|INVALID; red "
    "switch_offonly_off. toggle: the client presses a floor lamp twice in one frame; the second press asks for the state past "
    "the first, so the host ends on the second (off): rig: VERDICT switch-toggle PASS|FAIL|INVALID; red "
    "prop_switch_toggle_copy_base (client). level: the client forges an ask of level 9 on the hot plate (the host keeps it "
    "at 4) and one of level 9 on a lamp (the level is dropped): rig: VERDICT switch-level PASS|FAIL|INVALID; red "
    "prop_switch_level_noclamp (host). bindquiet: a live state held for a client copy not bound is written at the bind as a "
    "snapshot, with no click: rig: VERDICT switch-bindquiet PASS|FAIL|INVALID; red prop_act_bind_live (client). oillamp: the "
    "host drops an oil lamp and fuels it; the client walks to it and presses its action 4, which is cancelled on its copy and "
    "asked: the host's lamp must light and the client's copy read it lit: rig: VERDICT switch-oillamp PASS|FAIL|INVALID; red "
    "prop_switch_oil_lamp_off (client). remote: the refuse arm's walk with a wall light; the client then takes a TV remote "
    "into its hand, links it to that lamp by the remote's left click and presses the lamp from 15 m away by the remote's own "
    "right click, which must be granted and light the host's lamp: rig: VERDICT switch-remote PASS|FAIL|INVALID; reds "
    "prop_act_remote_reach_off (host) and prop_act_remote_resend_off (client). remote_other: the remote linked to a SECOND wall "
    "light, and a forged ask for the first, which must be refused as out of reach: rig: VERDICT switch-remote-other "
    "PASS|FAIL|INVALID; red prop_act_remote_key_off (host). lamps: oillamp, remote and remote_other in one game, "
    "rig: VERDICT switch-lamps; a red of theirs, set on both peers, goes on past a failed arm and the FAIL names every "
    "one. It MUTATES "
    "the world (props are dropped). Run it on a fresh host world.")
CFG_FLAG(prop_switch_host_refuse, "prop_switch_host_refuse", "dev", false, "VOTVCOOP_PROP_SWITCH_HOST_REFUSE",
    "Developer red arm of the switch drill (switch_drill=press on both peers); the host. 1 refuses every ask of the "
    "Switch family, so a client's press never switches the host's copy: the drill must FAIL at the first press. 0 = "
    "the host judges the ask and switches its copy, as designed.")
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
    "as a joiner's snapshot or inside the join's reconcile window too, so the rejoined client plays a click for each "
    "lamp the host switched on while it was away and the drill must FAIL. 0 = a joiner's states click nothing, as "
    "designed.")
CFG_FLAG(prop_switch_toggle_copy_base, "prop_switch_toggle_copy_base", "dev", false, "VOTVCOOP_PROP_SWITCH_TOGGLE_COPY_BASE",
    "Developer red arm of the switch drill (switch_drill=toggle on both peers); the client. 1 bases each press on the copy's "
    "current state instead of the newest press not answered yet, so two quick presses of a lamp both ask for on and the host "
    "ends on, and the drill must FAIL. 0 = the second press asks for the state past the first, as designed.")
CFG_FLAG(prop_switch_level_noclamp, "prop_switch_level_noclamp", "dev", false, "VOTVCOOP_PROP_SWITCH_LEVEL_NOCLAMP",
    "Developer red arm of the switch drill (switch_drill=level on both peers); the host. 1 takes an ask's level as it came, so "
    "the forged level of 9 reaches the hot plate and a level reaches a lamp, and the drill must FAIL. 0 = a level is kept to "
    "the plate's 0..4 and dropped for any other prop, as designed.")
CFG_FLAG(prop_act_bind_live, "prop_act_bind_live", "dev", false, "VOTVCOOP_PROP_ACT_BIND_LIVE",
    "Developer red arm of the switch drill (switch_drill=bindquiet on both peers); the client. 1 writes a state held for a copy "
    "not bound yet, at the bind, as the live state it arrived as, so a lamp clicks for a switch it never saw pressed and the "
    "drill must FAIL. 0 = it is written as a snapshot, with no transition and no click, as designed.")
CFG_FLAG(prop_switch_oil_lamp_off, "prop_switch_oil_lamp_off", "dev", false, "VOTVCOOP_PROP_SWITCH_OIL_LAMP_OFF",
    "Developer red arm of the switch drill (switch_drill=oillamp on both peers); the client. 1 takes the oil lamp out of the "
    "Switch family on this peer, so its press runs on the client's copy unasked and the drill must FAIL there. 0 = the press "
    "is cancelled on the copy and asked, as designed.")
CFG_FLAG(prop_act_remote_reach_off, "prop_act_remote_reach_off", "dev", false, "VOTVCOOP_PROP_ACT_REMOTE_REACH_OFF",
    "Developer red arm of the switch drill (switch_drill=remote on both peers); the host. 1 judges a sender holding a linked "
    "TV remote with the reach, as any press, so the far ask is refused and the drill must FAIL. 0 = a held remote's press on "
    "its linked prop is taken from anywhere, as designed.")
CFG_FLAG(prop_act_remote_resend_off, "prop_act_remote_resend_off", "dev", false, "VOTVCOOP_PROP_ACT_REMOTE_RESEND_OFF",
    "Developer red arm of the switch drill (switch_drill=remote on both peers); the client. 1 does not send the held remote's "
    "record again after its left click, so the host never sees the link, refuses the press, and the drill must FAIL. 0 = the "
    "link reaches the host, as designed.")
CFG_FLAG(prop_act_remote_key_off, "prop_act_remote_key_off", "dev", false, "VOTVCOOP_PROP_ACT_REMOTE_KEY_OFF",
    "Developer red arm of the switch drill (switch_drill=remote_other on both peers); the host. 1 takes any linked remote for a "
    "press on any prop, so the ask for a lamp the remote is not linked to is granted and the drill must FAIL. 0 = the link "
    "must name the prop, as designed.")
