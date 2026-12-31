// coop/config/config_registry_rows_dev_hand_tool.inc -- the [dev] rows of the held tool lane (coop/props/hand_tool_show):
// its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(hand_tool_show_off, "hand_tool_show_off", "dev", false, "VOTVCOOP_HAND_TOOL_SHOW_OFF",
    "Developer red arm of the held tool drill (the CLIENT): never set. This peer sends nothing of what its held tool does, so "
    "the host's copy of its hand shows no flame and no crank and the drill must say FAIL.")
