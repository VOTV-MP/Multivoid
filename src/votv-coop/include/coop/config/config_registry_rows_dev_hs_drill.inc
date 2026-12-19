// coop/config/config_registry_rows_dev_hs_drill.inc -- the [dev] rows of the host-start drill (coop/dev/hs_drill): its switch, the
// slot it plays and the arms that change what it does or what the product does under it. Included by
// config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(hs_drill, "hs_drill", "dev", false, "VOTVCOOP_HS_DRILL",
    "The host-start drill (one peer at the main menu, no session, drill_cursor on): it presses the game's own Start game, Story and "
    "the slot row named by hs_drill_slot, logs the slot screen's widget geometry and what the game keeps around lib_C::loadLevel, "
    "and PLAYS the save. Alone, the Play is the game's plain one: PASS on `hs: world ready, no intent`, FAIL the moment any "
    "intent is armed, bound or consumed. With hs_drill_host the walk goes on through the product's host bar and the window's Host. "
    "It ends on `rig: VERDICT hs-drill ...`, decided at the event. Changes no setting.")
CFG_STRING(hs_drill_slot, "hs_drill_slot", "dev", "", "VOTVCOOP_HS_DRILL_SLOT", false,
    "The hs_drill's slot: the full slot name as the game's slot list holds it (the rig's RIG_SLOT, e.g. s_test_screens2). "
    "Empty ends the drill at once.")
CFG_FLAG(hs_drill_host, "hs_drill_host", "dev", false, "VOTVCOOP_HS_DRILL_HOST",
    "With hs_drill: the walk to the slot screen goes on through the product's own controls: after the slot row it answers the game's "
    "save notice, presses the Host this game bar (ui/host_bar) and then the session window's Host (ui/host_session_settings), whose "
    "values are the net.lobby_* rows. PASS when the intent is consumed and `rig: READY hosting` follows, FAIL the moment it is "
    "dropped. With net.lobby_hosting automatic, net.lobby_listed on and the master down, the same walk is the dead-master arm.")
CFG_FLAG(hs_bind_red, "hs_bind_red", "dev", false, "VOTVCOOP_HS_BIND_RED",
    "RED of the host intent (coop/session/host_intent): the bind of an armed intent to the game's lib_C::loadLevel refuses, as if "
    "the game's load had not come from the armed Play, so the load drops the intent (`hs: intent dropped (loadLevel did not "
    "bind)`) and no session starts. Read once per process. A run with it on must end on that line; it changes no setting.")
CFG_FLAG(hs_sp_red, "hs_sp_red", "dev", false, "VOTVCOOP_HS_SP_RED",
    "RED of the plain Play: with hs_drill alone, the drill arms the host intent on the slot before it calls the game's plain Play, as "
    "if the product left an intent standing, so the world that loads consumes it (`hs: world ready, intent consumed -> hosting`). The "
    "single-player verdict must end FAIL on that event. Changes no setting.")
CFG_FLAG(hs_force_early_return, "hs_force_early_return", "dev", false, "VOTVCOOP_HS_FORCE_EARLY_RETURN",
    "DROP of the host intent (coop/session/host_intent): the Play of an armed intent returns at once without calling the game's "
    "Play stub, so nothing loads and the witness drops the intent (`hs: intent dropped (witness)`). With hs_drill_host the drill "
    "expects that drop and then plays the slot with the game's plain Play, which must PASS as single player with no intent. "
    "Read once per process. Changes no setting.")
