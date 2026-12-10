// coop/config/config_registry_rows_dev_prop_act_port.inc -- the [dev] rows of the families ported from Ghezra/Multivoid's prop verb
// lane onto prop_act (coop/props/prop_act_kit and the families built on it) and of their drill: its red arms. Included by
// config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(prop_act_port_ask_off, "prop_act_port_ask_off", "dev", false, "VOTVCOOP_PROP_ACT_PORT_ASK_OFF",
    "Developer red arm of the ported families' drill (the CLIENT): never set. A client's verb on a ported family's prop is not "
    "asked of the host: the game's own body runs on its copy alone, the host never runs it, and the drill must say FAIL (the "
    "verb never ran on the host).")
CFG_FLAG(prop_act_port_tell_off, "prop_act_port_tell_off", "dev", false, "VOTVCOOP_PROP_ACT_PORT_TELL_OFF",
    "Developer red arm of the ported families' drill's tell arms (the HOST): never set. A ported family's own body that moved its "
    "state on the host (a curio worked by the host's player) tells no client, so the witness's copy keeps its old state and the "
    "drill must say FAIL (the witness's copy did not take the host's state).")
CFG_FLAG(prop_act_port_gate_off, "prop_act_port_gate_off", "dev", false, "VOTVCOOP_PROP_ACT_PORT_GATE_OFF",
    "Developer red arm of the ported families' drill's gate arms (the CLIENT): never set. A body that is the host's alone (a "
    "varg's water entry) runs on a client's copy too, so its copy moves on its own and the drill must say FAIL (the client's "
    "copy moved without the host).")
CFG_FLAG(prop_act_touch_proof_off, "prop_act_touch_proof_off", "dev", false, "VOTVCOOP_PROP_ACT_TOUCH_PROOF_OFF",
    "Developer red arm of the touch arm's wrong-code step (the HOST): never set. The host's judge of a safe's opening skips the "
    "proof the game's own body takes (the typed code, or the hacksaw in hand), so an ask with a wrong code opens the safe and the "
    "drill must say FAIL (a refused-by-proof step ran on the host).")
CFG_FLAG(prop_act_self_any, "prop_act_self_any", "dev", false, "VOTVCOOP_PROP_ACT_SELF_ANY",
    "Developer red arm of the ported families' drill's forged arm (the HOST): never set. A Self ask (a verb on the asker's own "
    "player) is judged without the check that the player it names is the sender's own, so a forged ask naming another player "
    "runs and the drill must say FAIL (the forged ask ran).")
CFG_FLAG(prop_act_curio_cancel_off, "prop_act_curio_cancel_off", "dev", false, "VOTVCOOP_PROP_ACT_CURIO_CANCEL_OFF",
    "Developer red arm of the ported families' drill's obelisk arm (the CLIENT): never set. A client's copy of an obelisk runs its own "
    "walk-sphere waking instead of cancelling it, so the asker's copy wakes by itself ahead of the host's word and the drill must say "
    "FAIL (the asker's copy ran the waking).")
CFG_STRING(prop_act_port_drill, "prop_act_port_drill", "dev", "off", "VOTVCOOP_PROP_ACT_PORT_DRILL", false,
    "Drill (the host and BOTH clients, the same value): an arm a ported family's drill file registers (each family's own name, and "
    "the kinds below), or a comma list of them run one after another in one session (a batch: each arm its own props, the arm "
    "before's taken away, its own verdict and a time limit, then the host's `rig: VERDICT actport-batch DONE n=<count>`). The "
    "host spawns the arm's props ahead of its player; the first client (the asker) is walked to each by the director and presses "
    "the game's own verb, the second (the witness) is the copy that is judged. A family's arm runs its verbs in a row, each "
    "judged at the host's own event (the verb it ran, the commit it took) and on the witness's copy: rig: VERDICT "
    "actport-<arm>. tell: the host's own player works a prop and the witness's copy takes it. gate: the asker runs a host-only "
    "body on its copy and its copy does not move. join: the host seeds every family's join props before the joiner's cut and "
    "its snapshot takes them. Reds: prop_act_port_ask_off (a family's arm), prop_act_port_tell_off (tell), "
    "prop_act_port_gate_off (gate), prop_act_snapshot_off (join), prop_act_self_any (forged: the asker's Self ask names the "
    "witness's player and must be refused), prop_act_touch_proof_off (touch: a safe's wrong code must be refused).")
