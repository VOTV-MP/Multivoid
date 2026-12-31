// coop/config/config_registry_rows_dev_rename.inc -- the [dev] rows of a name changed during a session
// (coop/session/player_handshake_nick, coop/dev/rename_drill). Included by config_registry_rows_dev_siblings.inc at its
// end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(rename_drill, "rename_drill", "dev", "off", "off|trio|late", "VOTVCOOP_RENAME_DRILL",
    "Drill (every peer): the client in slot 1 changes its name, the host changes its own, then slot 1 asks for the host's "
    "new name and must get it with a number. The host judges its own roster and what every client says it reads, ending on "
    "rig: VERDICT rename. trio: slot 2 is in from the start and watches; late: the host mutes slot 1, slot 1 takes a new "
    "name, and slot 2, which joins then, must read the old one, and the new one after the mute is lifted. Each name is put "
    "back and the mute lifted at the end. Its red is nick_live_off=1; late also takes mute_drill_red=gate, on the host.")
CFG_FLAG(nick_live_off, "nick_live_off", "dev", false, "VOTVCOOP_NICK_LIVE_OFF",
    "Developer red arm of the rename drill: a changed name waits for the next join, as before NickChange, so the drill must "
    "FAIL.")
