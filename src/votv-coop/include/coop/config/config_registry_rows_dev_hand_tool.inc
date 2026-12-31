// coop/config/config_registry_rows_dev_hand_tool.inc -- the [dev] rows of the held tool lane (coop/props/hand_tool_show):
// its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(hand_tool_show_off, "hand_tool_show_off", "dev", false, "VOTVCOOP_HAND_TOOL_SHOW_OFF",
    "Developer red arm of the held tool drill (the CLIENT): never set. This peer sends nothing of what its held tool does, so "
    "the host's copy of its hand shows no flame and no crank and the drill must say FAIL.")
CFG_FLAG(hand_tool_beam_twice, "hand_tool_beam_twice", "dev", false, "VOTVCOOP_HAND_TOOL_BEAM_TWICE",
    "Developer red arm of the held tool drill (the CLIENT): never set. This client's own arir gun beam keeps its body, so its "
    "hits run on this machine too and the drill must say FAIL.")
CFG_FLAG(hand_tool_ask_off, "hand_tool_ask_off", "dev", false, "VOTVCOOP_HAND_TOOL_ASK_OFF",
    "Developer red arm of the held tool drill's throw arm (the CLIENT): never set. This client does not ask the host to fire "
    "a gun it syncs when it hits hard, so the host fires nothing and the drill must say FAIL.")
CFG_FLAG(hand_tool_beam_delivery_off, "hand_tool_beam_delivery_off", "dev", false, "VOTVCOOP_HAND_TOOL_BEAM_DELIVERY_OFF",
    "Developer red arm of the held tool drill (the HOST): never set. An arir gun beam's hit on a guest's player is not "
    "delivered to that guest, so the guest beside the struck host is not hurt and the drill must say FAIL.")
CFG_FLAG(hand_tool_keep_off, "hand_tool_keep_off", "dev", false, "VOTVCOOP_HAND_TOOL_KEEP_OFF",
    "Developer red arm of the held tool drill (the HOST): never set. A record written into a hand's copy of an arir gun sets "
    "the copy's `opened` to what the record says, so a closed gun opens there again and the drill must say FAIL.")
CFG_FLAG(hand_tool_join_off, "hand_tool_join_off", "dev", false,"VOTVCOOP_HAND_TOOL_JOIN_OFF",
    "Developer red arm of the held tool drill's join arm (the HOST): never set. A joiner is told of no held tool's state, so "
    "its copy of the lit flamethrower shows no flame and the drill must say FAIL.")
CFG_ENUM(hand_tool_drill, "hand_tool_drill", "dev", "off", "off|play|join|throw|all", "VOTVCOOP_HAND_TOOL_DRILL",
    "Drill (every peer, the same value): a client's held tool is seen by everyone. The host's verdict is 'rig: VERDICT htool "
    "PASS|FAIL|INVALID'. play (a host and one client): slot 1 takes a flamethrower, lights and releases it, takes a crank "
    "flashlight and cranks it, then takes an arir gun, opens it, fires it at a rock the host lays 16 m from it, puts it away "
    "and takes it out again still open, fires it at the host's player and at last closes it, after which the host writes the hand's record, which says open, into its copy once more; the host's copy of its hand must show the flame active, then not, the crank and the "
    "open gun, the host must fire the shot and hit the rock, slot 1's own machine must have refused no damage for that "
    "beam, the gun taken out open must be open on the host, the last shot must hurt the host's player and, by one delivered hit, "
    "slot 1's own, which stands beside it, and the closed gun must stay closed on the host. join (a host and two clients): slot 1 "
    "keeps its flame lit and slot 2, joining after, must see it on its copy. throw (a host and one client): slot 1 takes the "
    "syncing of an arir gun the host lays ahead of it, walks away and runs the gun's hard hit, and the host must fire it. "
    "all: play and then throw, in one game. With beam_twice, beam_delivery_off, ask_off or keep_off set (on every peer), a "
    "failed step is recorded, the drill goes on, and the verdict names every one (steps gun, shot, player, shut, throw). "
    "Reds: hand_tool_show_off, hand_tool_beam_twice, hand_tool_ask_off (throw) on slot 1, hand_tool_beam_delivery_off, hand_tool_keep_off and hand_tool_join_off (join) on the host. It MUTATES the world (the flame burns and the beam breaks what they reach). Lines tagged "
    "[HTOOL-DRILL].")
