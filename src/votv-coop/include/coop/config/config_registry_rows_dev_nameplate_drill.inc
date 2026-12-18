// coop/config/config_registry_rows_dev_nameplate_drill.inc -- the [dev] row of the nameplate drill (coop/dev/nameplate_drill.h).
// Included by config_registry_rows_dev_siblings.inc at its end, as _dev_nameplate_probe.inc is, so the row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(nameplate_drill, "nameplate_drill", "dev", "off", "off|green|red|bubble", "VOTVCOOP_NAMEPLATE_DRILL",
    "Drill of the native nameplate (a host with one client in its world; the client plays no part, except in 'bubble'). 'green': once client 1's "
    "plate is on the host's screen, well inside the view, and its widget has been laid out after its first placement, the host "
    "reads what the engine holds: the plate is in the viewport and visible, its nick text is the peer's nickname, its bar "
    "reads the snapshot's health, and its rect (in window pixels) has its centre within 40 px of the projected head's x and "
    "its bottom no lower than 4 px below the head. A screenshot (coop-screenshots/nameplate_drill.png) is taken before any "
    "verdict, so a FAIL has its picture too. The first check that fails says FAIL and ends the drill; all of them holding "
    "says 'rig: VERDICT nameplate PASS'; 120 ticks later it logs the reading again with a second picture "
    "(nameplate_drill_later.png), as evidence only. INVALID when the plate never comes on screen inside the view or is shown "
    "and never laid out. 'red' (developer red arm, never set) adds the plate to the viewport and never places it, so it stays "
    "at the top-left corner, and expects FAIL at the rect check. 'bubble': the green checks, then the host waits for the "
    "game's emoji table and says the chat drill's cue, client 1 says the chat drill's bubble line, and when the bubble over "
    "the plate is drawn past its pop-in the host takes nameplate_drill_bubble.png and says 'rig: VERDICT nameplate-bubble "
    "PASS' if the bubble holds an emote, an emote with an effect and an animated run (chat_bubble_rich_off must FAIL it). "
    "Writes nothing but the screenshots.")
