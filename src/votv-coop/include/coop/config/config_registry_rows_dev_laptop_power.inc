// coop/config/config_registry_rows_dev_laptop_power.inc -- the [dev] rows of the drill of the base computer's power
// (coop/dev/laptop_power_drill): its arm, and the red arms of coop/interactables/laptop_power and
// laptop_power_intent. Included by config_registry_rows.inc among the [dev] rows. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(laptop_power_drill, "laptop_power_drill", "dev", "off", "off|walk|join-on|join-mid|alone",
    "VOTVCOOP_LAPTOP_POWER_DRILL",
    "Drill, the base computer's power; set on BOTH peers, one client. walk: a client and the host press the computer "
    "in turn and together, through a held claim, a hit, a blackout and a client that leaves, and every step says PASS "
    "or FAIL with what both computers settled on. join-on: the joiner of a computer that stands on follows it by the "
    "shortened chain. join-mid (with --rejoin, as join-on): the joiner arrives while a chain is in flight and "
    "both computers end on. alone: a host with no client ever (mp.py menudrill --host-world). Ends on 'rig: VERDICT "
    "pc-power PASS|FAIL|INVALID'; a time bound only says INVALID.")
CFG_ENUM(laptop_power_red, "laptop_power_red", "dev", "off", "off|follow|ask|arm", "VOTVCOOP_LAPTOP_POWER_RED",
    "Developer red arm of the computer's power drill: never set. follow (the client) ignores the host's level; ask "
    "(the client) lets its own press run and sends nothing; arm (both) lets the tracker arm on the computer's anim "
    "after a press alone. The walk drill must FAIL under each, join-on and join-mid under follow.")
