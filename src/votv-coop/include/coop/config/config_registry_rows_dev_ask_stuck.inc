// coop/config/config_registry_rows_dev_ask_stuck.inc -- the [dev] row of the ask-stuck drill (coop/props/
// prop_act_host). Included by config_registry_rows_dev_siblings.inc, so the row keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(ask_stuck_drill, "ask_stuck_drill", "dev", "off", "off|ready|reservation|body|contents|gate|again|swap",
    "VOTVCOOP_ASK_STUCK_DRILL",
    "Drill, which host-side cause leaves a guest's asks to take without an answer; set on BOTH peers, to the same value. "
    "The host puts six crowbars in front of the guest, the guest pockets one, then asks for four more while the cause is "
    "held and for one after it is let go; every ask says how it ended and after how long. ready: the guest's slot is not "
    "world-ready. reservation: the guest's commit never reaches the host. body: the host has no body for the guest. "
    "contents: a box's contents are still owed to the guest. gate: the guest's join gate is left open. again: nothing "
    "is held; the host leaves to the menu and hosts its save again, and the guest joins again and takes two. swap: as "
    "again, but the guest's process starts a New Game and hosts it, and the other joins, takes two and holds a box. "
    "Ends on rig: VERDICT ask-stuck PASS|FAIL|INVALID. On a fresh host world: it MUTATES it.")
