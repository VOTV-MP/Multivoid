// coop/config/config_registry_rows_dev_hand_tool.inc -- the [dev] rows of the held tool lane (coop/props/hand_tool_show):
// its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(hand_tool_show_off, "hand_tool_show_off", "dev", false, "VOTVCOOP_HAND_TOOL_SHOW_OFF",
    "Developer red arm of the held tool drill (the CLIENT): never set. This peer sends nothing of what its held tool does, so "
    "the host's copy of its hand shows no flame and no crank and the drill must say FAIL.")
CFG_ENUM(hand_tool_drill, "hand_tool_drill", "dev", "off", "off|play|join", "VOTVCOOP_HAND_TOOL_DRILL",
    "Drill (every peer, the same value): a client's held tool is seen by everyone. The host's verdict is 'rig: VERDICT htool "
    "PASS|FAIL|INVALID'. play (a host and one client): slot 1 takes a flamethrower, lights and releases it, then takes a crank "
    "flashlight and cranks it; the host's copy of its hand must show the flame active, then not, and the crank must be shown. "
    "join (a host and two clients): slot 1 keeps its flame lit and slot 2, joining after, must see it on its copy. Red: "
    "hand_tool_show_off (slot 1). It MUTATES the world (the flamethrower burns what it reaches). Lines tagged [HTOOL-DRILL].")
