// coop/config/config_registry_rows_dev_console.inc -- the [dev] rows of the SAT consoles' drill (coop/dev/console_drill)
// and of the red arms in the code it judges. Included by config_registry_rows_dev_siblings.inc at its end. The entry
// forms are config_registry_rows.inc's.

CFG_STRING(console_drill, "console_drill", "dev", "off", "VOTVCOOP_CONSOLE_DRILL", false,
    "Drill of the SAT consoles; set on the host and BOTH clients (the rig's --clients 2). off, or a comma list of parts, run "
    "in the order written. box -- the client in slot 1 walks from one console's box into another's: the host's terminal "
    "keeps its console's name and slot 1's shows the console it stands at. print -- slot 1 and then the host type a line "
    "that only prints at one console, and slot 2 at that console reads both; slot 1 also types a command of its own, "
    "steps to the other console and back, and reads its answer there still; muted by the host, slot 1 types a line no "
    "command names, sv.ping and a bare sd.cal with words of the drill's own, sv.check with a server's name and then time, "
    "is told of each of the first three, and slot 2 reads none of those words and reads sv.check's answer. alert -- "
    "MUTATES the world: the host fits the "
    "desk's Server Alert module and breaks a server; every terminal holds its line once and both clients' consoles ring. "
    "The host says the one verdict, rig: VERDICT console. Reds: sat_box_off, sat_print_off, console_view_off, "
    "sat_mute_off, alert_terminal_off, server_alert_cue_off, server_alert_ring_off.")
CFG_WORDS(console_drill, "off", "box|print|alert")
CFG_FLAG(sat_box_off, "sat_box_off", "dev", false, "VOTVCOOP_SAT_BOX_OFF",
    "Developer red arm of the console drill's box part (the host): never set. Another player's step into a console's box "
    "renames this machine's terminal, as before, and this player's own does not move the console shown, so the drill must "
    "FAIL.")
CFG_FLAG(sat_print_off, "sat_print_off", "dev", false, "VOTVCOOP_SAT_PRINT_OFF",
    "Developer red arm of the console drill's print part (every peer): never set. A console line that only prints runs on its "
    "typist's terminal, as before, so no other player at that console reads it and the drill must FAIL.")
CFG_FLAG(console_view_off, "console_view_off", "dev", false, "VOTVCOOP_CONSOLE_VIEW_OFF",
    "Developer red arm of the console drill's print part (every peer): never set. A console left keeps nothing of what the "
    "terminal showed at it, as before, so the typist's own answer is gone when it steps back and the drill must FAIL.")
CFG_FLAG(sat_mute_off, "sat_mute_off", "dev", false, "VOTVCOOP_SAT_MUTE_OFF",
    "Developer red arm of the console drill's print part (the host): never set. The console does not ask the mute about a "
    "line, so the drill must FAIL.")
CFG_FLAG(alert_terminal_off, "alert_terminal_off", "dev", false, "VOTVCOOP_ALERT_TERMINAL_OFF",
    "Developer red arm of the console drill's alert part (the host): never set. A broken-device alert goes onto the ROOT "
    "console alone, so a player whose terminal shows another console, or none, never reads it and the drill must FAIL.")
CFG_FLAG(server_alert_cue_off, "server_alert_cue_off", "dev", false, "VOTVCOOP_SERVER_ALERT_CUE_OFF",
    "Developer red arm of the console drill's alert part (the host): never set. The host's console alarm that rang tells no "
    "client, so the drill must FAIL.")
CFG_FLAG(server_alert_ring_off, "server_alert_ring_off", "dev", false, "VOTVCOOP_SERVER_ALERT_RING_OFF",
    "Developer red arm of the console drill's alert part (the clients): never set. A client takes the host's cue and rings "
    "nothing, so the drill must FAIL.")
