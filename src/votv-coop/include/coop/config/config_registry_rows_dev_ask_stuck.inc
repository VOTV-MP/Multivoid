// coop/config/config_registry_rows_dev_ask_stuck.inc -- the [dev] rows of the ask-stuck drill (coop/props/
// prop_act_host): the drill and the red of its changes of places. Included by config_registry_rows_dev_siblings.inc,
// so the rows keep their place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(ask_stuck_drill, "ask_stuck_drill", "dev", "off",
    "off|ready|reservation|body|contents|gate|again|swap|turns|switches|pause_signals|pause_mails|pause_host",
    "VOTVCOOP_ASK_STUCK_DRILL",
    "Drill, which host-side cause leaves a guest's asks to take without an answer; set on BOTH peers, to the same value. "
    "The host puts six crowbars in front of the guest, the guest pockets one, then asks for four more while the cause is "
    "held and for one after it is let go; every ask says how it ended and after how long. An ask given up (N) must "
    "have left the host's queue; "
    "a queue full fails at once, and so does a last ask that is not granted. ready: the guest's slot is not "
    "world-ready. reservation: the guest's commit never reaches the host. body: the host has no body for the guest. "
    "contents: a box's contents are still owed to the guest. gate: the guest's join gate is left open, the host says a "
    "join's beacon each second, and nothing but the fast lane may reach the guest. switches: the body cause, the guest "
    "presses two desk lamps, waits for both asks to be given up and takes one crowbar. ask_withdraw_off on the guest "
    "is the red of body, contents and switches. again: nothing "
    "is held; the host leaves to the menu and hosts its save again, and the guest joins again and takes two. swap: as "
    "again, but the guest's process starts a New Game and hosts it, and the other joins, takes two and holds a box. "
    "turns: as swap, then the first host starts a New Game and hosts it in a third session, the other takes two, and "
    "leaves while the host counts its rows. A copy that stands by its key with no element id is taken anyway and "
    "said as U (refused as not ready), D (taken here alone) or K (the host's copy ended with it). pause_signals and "
    "pause_mails: after the first crowbar the guest holds that lane's incoming rows (a HELD line), the host makes 300 "
    "rows, and at 256 waiting the guest takes four crowbars in turn; a take not answered is a FAIL, and four granted "
    "with no row left waiting after the let-go is a PASS. pause_host: the host holds its signal lane, the guest makes "
    "257 signals, the last two equal, and takes when the host says so. again also saves three signals in the host's "
    "loaded slot before it leaves, and the host says what its lane sent as new after the load. Ends on rig: "
    "VERDICT ask-stuck PASS|FAIL|INVALID. On a fresh host world: it MUTATES it.")
CFG_FLAG(element_world_end_off, "element_world_end_off", "dev", false, "VOTVCOOP_ELEMENT_WORLD_END_OFF",
    "Red of the ask-stuck drill's swap and turns arms: a world's end keeps its local prop rows and grime decal rows, so "
    "a later session of the same process collides with their ids. Set on BOTH peers.")
