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
    "save notice, presses the Host this game bar (ui/host_bar), puts the session window's keys through their steps (Enter and Escape "
    "in the name box, Escape closing it without reaching the game's menu, the menu's keyboard given back at the close, shown by a "
    "control with the give-back skipped once) and then presses the window's Host "
    "(ui/host_session_settings), whose values are the net.lobby_* rows. PASS when the intent is consumed and `rig: READY hosting` follows, FAIL the moment it is "
    "dropped. With net.lobby_hosting automatic, net.lobby_listed on and the master down, the same walk is the dead-master arm.")
CFG_FLAG(hs_drill_port, "hs_drill_port", "dev", false, "VOTVCOOP_HS_DRILL_PORT",
    "With hs_drill_host: after the window's key steps the drill reads the line naming the save, then types "
    "blanks in the password box (which ask no password), types a password, unticks Show in the server browser and erases the "
    "password, and reads the line under the answers after each: it must say who can join the game they make and how the picked "
    "connection is set up, which for port forwarding (net.lobby_hosting direct) names net.port. A picture of each in "
    "coop-screenshots. Then the hidden game is hosted and its open port judged. A port forwarding run sets net.port off the "
    "default (mp.py --port); on the default the drill is INVALID. The "
    "run's settings must open the window listed, with no password.")
CFG_FLAG(hs_drill_port_red, "hs_drill_port_red", "dev", false, "VOTVCOOP_HS_DRILL_PORT_RED",
    "RED of the window's port line (with hs_drill_port and net.lobby_hosting direct): the window names the default port whatever "
    "net.port says, so with net.port off the default the walk must end FAIL (`the line for port forwarding does not name "
    "net.port`). Changes no setting.")
CFG_FLAG(hs_drill_port_busy, "hs_drill_port_busy", "dev", false, "VOTVCOOP_HS_DRILL_PORT_BUSY",
    "With hs_drill_host and net.lobby_hosting direct: the drill binds a plain IPv4 UDP socket on net.port and holds it, and the "
    "host's check of the port counts this process's own sockets. PASS when the window's Host is refused and the status line names "
    "the port, with a picture of it in coop-screenshots; FAIL if the session hosts on that port. A port the drill cannot bind is "
    "INVALID. Changes no setting.")
CFG_FLAG(hs_drill_port_busy_red, "hs_drill_port_busy_red", "dev", false, "VOTVCOOP_HS_DRILL_PORT_BUSY_RED",
    "RED of the busy-port arm (with hs_drill_port_busy): the host does not ask who holds its port, so it starts beside the drill's "
    "socket and the walk must end FAIL (`the session is hosting on UDP port`). Changes no setting.")
CFG_FLAG(hs_bind_red, "hs_bind_red", "dev", false, "VOTVCOOP_HS_BIND_RED",
    "RED of the host intent (coop/session/host_intent): the bind of an armed intent to the game's lib_C::loadLevel refuses, as if "
    "the game's load had not come from the armed Play, so the load drops the intent (`hs: intent dropped (loadLevel did not "
    "bind)`) and no session starts. Read once per process. A run with it on must end on that line; it changes no setting.")
CFG_FLAG(hs_alone_red, "hs_alone_red", "dev", false, "VOTVCOOP_HS_ALONE_RED",
    "RED of the host intent's play-alone notice (with hs_bind_red and hs_drill_expect_alone): a drop that should be told is not "
    "marked, so no notice comes at the world's Gameplay edge and the walk must end FAIL. Changes no setting.")
CFG_FLAG(hs_sp_red, "hs_sp_red", "dev", false, "VOTVCOOP_HS_SP_RED",
    "RED of the plain Play: with hs_drill alone, the drill arms the host intent on the slot before it calls the game's plain Play, as "
    "if the product left an intent standing, so the world that loads consumes it (`hs: world ready, intent consumed -> hosting`). The "
    "single-player verdict must end FAIL on that event. Changes no setting.")
CFG_FLAG(hs_force_early_return, "hs_force_early_return", "dev", false, "VOTVCOOP_HS_FORCE_EARLY_RETURN",
    "DROP of the host intent (coop/session/host_intent): the Play of an armed intent returns at once without calling the game's "
    "Play stub, so nothing loads and the witness drops the intent (`hs: intent dropped (witness)`). With hs_drill_host the drill "
    "expects that drop and then plays the slot with the game's plain Play, which must PASS as single player with no intent. "
    "Read once per process. Changes no setting.")
CFG_FLAG(hs_drill_expect_fallback, "hs_drill_expect_fallback", "dev", false, "VOTVCOOP_HS_DRILL_EXPECT_FALLBACK",
    "With hs_drill_host: the dead-master arm. The walk expects the announce to get no answer, so the session is hosted by address and "
    "the host says so (host_notice's unlisted notice, after `host_start: the announce failed`): PASS needs that notice before "
    "`rig: READY hosting`, and a run where it never came is FAIL. Run it with net.lobby_listed on, net.lobby_hosting automatic and "
    "net.master_custom naming nothing that answers. Changes no setting.")
CFG_FLAG(hs_drill_expect_alone, "hs_drill_expect_alone", "dev", false, "VOTVCOOP_HS_DRILL_EXPECT_ALONE",
    "With hs_drill_host and hs_bind_red: the drop `loadLevel did not bind` is expected, and the walk waits for the world's "
    "Gameplay edge (`hs: world ready, no intent`). PASS when exactly one failed notice has been said there and it is the "
    "play-alone one; none or another is FAIL. In every other arm that notice is a FAIL. Without hs_bind_red the walk is "
    "INVALID. Changes no setting.")
CFG_FLAG(hs_drill_relay, "hs_drill_relay", "dev", false, "VOTVCOOP_HS_DRILL_RELAY",
    "With hs_drill_host: the dead-master arm under Always use the relay. PASS when the start is refused with the relay's own "
    "reason and the way back to hosting, "
    "no session hosts and no announce is kept; `rig: READY hosting` is FAIL. Run it with net.online_services on, net.ice relay, net.lobby_hosting "
    "auto and net.master_custom naming nothing that answers. Changes no setting.")
CFG_FLAG(hs_drill_relay_red, "hs_drill_relay_red", "dev", false, "VOTVCOOP_HS_DRILL_RELAY_RED",
    "RED of the relay arm (with hs_drill_relay): the host does not ask net.ice before it falls back to an open port, so the walk must "
    "end FAIL (`the session is hosting by address with net.ice relay`). Changes no setting.")
CFG_STRING(hs_drill_slot_good, "hs_drill_slot_good", "dev", "", "VOTVCOOP_HS_DRILL_SLOT_GOOD", false,
    "The slot the hs_drill plays after the version panel's Back (hs_drill_version_back): a slot whose version matches the game's, "
    "named in full as the slot list holds it. Empty ends that arm at once.")
CFG_FLAG(hs_drill_version_back, "hs_drill_version_back", "dev", false, "VOTVCOOP_HS_DRILL_VERSION_BACK",
    "With hs_drill_host and hs_drill_slot naming a slot whose save carries another game version (tools/rig_oldversion_slot.py makes "
    "one): the host's Play opens the game's Launch-anyways panel, the drill presses the panel's Back, the intent must drop with "
    "`hs: intent dropped (version back)` and release the script gate, and the plain Play of hs_drill_slot_good must PASS as single "
    "player. On a slot of the game's own version the panel never opens: FAIL. Changes no setting.")
CFG_FLAG(hs_drill_rehost, "hs_drill_rehost", "dev", false, "VOTVCOOP_HS_DRILL_REHOST",
    "With hs_drill_host: the walk hosts, leaves for the main menu through the pause menu's own Menu button, and hosts again on the new "
    "menu. PASS at the second `rig: READY hosting`; a drop, or a start refused on the second round, is FAIL. Changes no setting.")
CFG_FLAG(hs_drill_newsave, "hs_drill_newsave", "dev", false, "VOTVCOOP_HS_DRILL_NEWSAVE",
    "The new-save arm (with hs_drill): after Start game and Story the drill opens the game's create form, types a fresh name, stands "
    "a stale player profile in that name's profile folder and confirms: the profile must go (coop/save/new_save_forget); then it "
    "confirms the same name again, which the game refuses as taken, and the stale profile must stay. It deletes the save it made. "
    "Changes no setting.")
CFG_FLAG(hs_drill_newsave_red, "hs_drill_newsave_red", "dev", false, "VOTVCOOP_HS_DRILL_NEWSAVE_RED",
    "RED of the new-save arm: the stale profile is stood in a folder no forget of the new name reaches, so the first confirm must end "
    "FAIL (`the stale profile of a new save was not removed`). Changes no setting.")
CFG_FLAG(hs_drill_window_red, "hs_drill_window_red", "dev", false, "VOTVCOOP_HS_DRILL_WINDOW_RED",
    "RED of the host window's keys (with hs_drill_host): the window's handler for Escape and Enter does nothing, so the posted Enter "
    "in the name box leaves the box on the keyboard, and the walk must end FAIL (`Enter was handled and the name box still holds "
    "the keyboard`). Changes no setting.")
CFG_ENUM(hs_drill_rows, "hs_drill_rows", "dev", "off", "off|on|combodeaf|keysdeaf", "VOTVCOOP_HS_DRILL_ROWS",
    "With hs_drill_host: in place of the window's key steps, the drill answers the window's two drop-downs by posted clicks "
    "through their lists (player limit 8 and the other connection type): the window must follow and write nothing, Back and "
    "open again must show the stored answers, and after the Host the two settings must hold the picks and the session start "
    "with them. The stored player limit must not be 8. combodeaf is the red arm: the window ignores the drop-downs' choice, "
    "so the walk must end FAIL (`the choice did not reach the window`). keysdeaf is the red arm of the keys: the window takes "
    "Escape though a list is down, so the walk must end FAIL (`Escape on an open list closed the window`). The two settings "
    "are put back at the end.")
