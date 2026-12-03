// coop/config/config_registry_rows_dev_churn.inc -- the [dev] rows of the butter churn drill (coop/props/butter_churn_sync):
// its red arms and the knob that returns a take. Included by config_registry_rows_dev_siblings.inc after the switch rows, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(churn_tick_send_off, "churn_tick_send_off", "dev", false, "VOTVCOOP_CHURN_TICK_SEND_OFF",
    "Developer red arm of the butter churn drill (churn_drill=churn on both peers); the host. 1 does not announce the "
    "butter edge of the host's own churn tick, so the client's copy never learns the butter and the drill must FAIL at "
    "the host's drill ping. 0 = the edge is sent to every client, as designed.")
CFG_FLAG(churn_gate_off, "churn_gate_off", "dev", false, "VOTVCOOP_CHURN_GATE_OFF",
    "Developer red arm of the butter churn drill (churn_drill=churn on both peers); the client. 1 lets the client's own "
    "crank, pour and take run on its copy instead of asking the host, so the drill must FAIL at the first count of its "
    "action 4 running ungated. 0 = a press is refused on the copy and asked, as designed.")
CFG_FLAG(churn_grant_twice, "churn_grant_twice", "dev", false, "VOTVCOOP_CHURN_GRANT_TWICE",
    "Developer red arm of the butter churn drill (churn_drill=take or race on both peers); the host. 1 keeps no "
    "reservation, so a second ask for the same butter is granted too and the drill must FAIL at the second grant. 0 = a "
    "take is reserved for its asker and a second is refused, as designed.")
CFG_FLAG(churn_holder_off, "churn_holder_off", "dev", false, "VOTVCOOP_CHURN_HOLDER_OFF",
    "Developer red arm of the butter churn drill (churn_drill=race on both peers); the host. 1 does not check that an "
    "answer to a grant comes from the one the grant went to, so a forged answer clears the butter and the drill must FAIL "
    "there. 0 = an answer from a peer that holds no reservation is refused, as designed.")
CFG_FLAG(churn_pour_nohand, "churn_pour_nohand", "dev", false, "VOTVCOOP_CHURN_POUR_NOHAND",
    "Developer red arm of the butter churn drill (churn_drill=nohand on both peers); the host. 1 does not check the "
    "asker's hand for a carton of milk, neither at the ask nor at its answer, so a pour with an empty hand fills the "
    "churn and the drill must FAIL when the milk rises. 0 = a pour needs the carton, as designed.")
CFG_FLAG(churn_reach_off, "churn_reach_off", "dev", false, "VOTVCOOP_CHURN_REACH_OFF",
    "Developer red arm of the butter churn drill (churn_drill=far on both peers); the host. 1 does not measure the "
    "sender's reach of the churn, so a crank forged from far away runs and the drill must FAIL at the first rise of the "
    "host's speed. 0 = a sender out of reach is refused and answered, as designed.")
CFG_FLAG(churn_pocket_refuse, "churn_pocket_refuse", "dev", false, "VOTVCOOP_CHURN_POCKET_REFUSE",
    "Developer knob of the butter churn drill (churn_drill=take on both peers); the client. 1 cancels the client's "
    "putObjectInventory2 while a granted take runs, as a full inventory would leave the butter unpocketed: the take must "
    "be returned, the host keep its butter and the drill pass at the host's answer. 0 = the butter is pocketed, as played.")
CFG_ENUM(churn_drill, "churn_drill", "dev", "off", "off|churn|take|return|race|pour|nohand|far", "VOTVCOOP_CHURN_DRILL",
    "Drill, the butter churn; set on BOTH peers, with VOTVCOOP_CAN_DIR on both. The host drops a churn in front of itself "
    "and the client walks to it with the director. churn: the host seeds its churn with a little milk and the client "
    "presses its crank once; the press must be asked and run nowhere on the copy, and the host's butter state must land "
    "before the host's drill ping: rig: VERDICT churn PASS|FAIL|INVALID. take: after the crank the client takes the butter "
    "(asked, granted, pocketed into its own inventory, confirmed): the host's butter clear, one butter more in the "
    "client's inventory, no butter prop in the host's world: rig: VERDICT churn-take. return: the take with "
    "churn_pocket_refuse on the client: the butter is returned and the host keeps it: rig: VERDICT churn-return. race: a "
    "forged answer with no reservation is refused, and two takes asked together make one grant and one refusal: rig: "
    "VERDICT churn-race. pour: the client's hand takes a carton of milk and pours it: rig: VERDICT churn-pour. nohand: a "
    "pour forged with an empty hand is refused: rig: VERDICT churn-nohand. far: a crank forged from 15 m or more away is "
    "refused and answered: rig: VERDICT churn-far. Reds: churn_tick_send_off and churn_gate_off for churn, "
    "churn_grant_twice for take or race, churn_holder_off for race, churn_pour_nohand for nohand, churn_reach_off for "
    "far. It MUTATES the world (a churn is dropped). Run it on a fresh host world.")
