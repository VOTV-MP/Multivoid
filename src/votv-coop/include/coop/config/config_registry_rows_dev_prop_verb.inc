// coop/config/config_registry_rows_dev_prop_verb.inc -- the [dev] rows of the prop verb drill (coop/props/prop_verb_sync):
// the drill's row and its red arms. Included by config_registry_rows_dev_siblings.inc after the churn rows, so each row keeps
// its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(prop_verb_gate_off, "prop_verb_gate_off", "dev", false, "VOTVCOOP_PROP_VERB_GATE_OFF",
    "Developer red arm of the prop verb drill (prop_verb_drill=chest or hive on both peers); the client. 1 lets the client's "
    "own open, gold, bees and honey run on its copy instead of asking the host, so the drill must FAIL at the host's state, "
    "which never moves. 0 = a verb is refused on the copy and asked, as designed.")
CFG_FLAG(prop_verb_reach_off, "prop_verb_reach_off", "dev", false, "VOTVCOOP_PROP_VERB_REACH_OFF",
    "Developer red arm of the prop verb drill (prop_verb_drill=far on both peers); the host. 1 does not measure the sender's "
    "reach of the prop, so an open forged from far away runs and the drill must FAIL at the host's lid. 0 = a sender out of "
    "reach is refused and answered, as designed.")
CFG_FLAG(prop_verb_grant_twice, "prop_verb_grant_twice", "dev", false, "VOTVCOOP_PROP_VERB_GRANT_TWICE",
    "Developer red arm of the prop verb drill (prop_verb_drill=race on both peers); the host. 1 keeps no reservation, so a "
    "second bees ask for the same hive is granted too and the drill must FAIL at the second grant. 0 = a grant is reserved "
    "for its asker and a second is refused, as designed.")
CFG_FLAG(prop_verb_holder_off, "prop_verb_holder_off", "dev", false, "VOTVCOOP_PROP_VERB_HOLDER_OFF",
    "Developer red arm of the prop verb drill (prop_verb_drill=race on both peers); the host. 1 does not check that an answer "
    "to a grant comes from the one the grant went to, so a forged 'bees went in' fills the hive and the drill must FAIL there. "
    "0 = an answer from a peer that holds no reservation is refused, as designed.")
CFG_ENUM(prop_verb_drill, "prop_verb_drill", "dev", "off", "off|chest|hive|race|far", "VOTVCOOP_PROP_VERB_DRILL",
    "Drill, the prop verb lane; set on BOTH peers, with VOTVCOOP_CAN_DIR on both. The host drops a treasure chest and a bee "
    "box in front of itself and the client walks to them with the director. chest: the host gives the chest its key and gold; "
    "the client opens it and takes the gold, each asked and run on the host: the host's lid open, its gold gone, its points "
    "up by 5000, the client's copy open with no gold: rig: VERDICT verb-chest PASS|FAIL|INVALID. hive: the client puts bees "
    "in (granted, the bees gone from its hand, the host's hive with bees); the host fills the hive; the client takes the "
    "honey with an empty jar (granted, the jar gone, the host's hive empty): rig: VERDICT verb-hive. race: a forged 'bees "
    "went in' with no grant is refused, and two bees asks sent together make one grant: rig: VERDICT verb-race. far: an "
    "open forged from 20 m is refused and the host's lid stays shut: rig: VERDICT verb-far.")
