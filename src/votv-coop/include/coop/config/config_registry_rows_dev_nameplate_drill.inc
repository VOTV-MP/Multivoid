// coop/config/config_registry_rows_dev_nameplate_drill.inc -- the [dev] rows of the nameplate drill (coop/dev/nameplate_drill.h).
// Included by config_registry_rows_dev_siblings.inc at its end, as _dev_nameplate_probe.inc is, so the rows keep their place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(nameplate_drill, "nameplate_drill", "dev", "off", "off|green|red|bubble|styles|styles_off_ignored|hold", "VOTVCOOP_NAMEPLATE_DRILL",
    "Drill of the native nameplate (a host with one client in its world; the client plays no part, except in 'bubble', 'styles' and 'hold'). 'green': once client 1's "
    "plate is on the host's screen, well inside the view, and its widget has been laid out after its first placement, the host "
    "reads what the engine holds: the plate is in the viewport and visible, its nick text is the peer's nickname, its health element "
    "holds what the viewer's style names at the snapshot's health, and its rect (in window pixels) has its centre within 40 px of the projected head's x and "
    "its bottom no lower than 4 px below the head. A screenshot (coop-screenshots/nameplate_drill.png) is taken before any "
    "verdict, so a FAIL has its picture too. The first check that fails says FAIL and ends the drill; all of them holding "
    "says 'rig: VERDICT nameplate PASS'; 120 ticks later it logs the reading again with a second picture "
    "(nameplate_drill_later.png), as evidence only. INVALID when the plate never comes on screen inside the view or is shown "
    "and never laid out. 'red' (developer red arm, never set) adds the plate to the viewport and never places it, so it stays "
    "at the top-left corner, and expects FAIL at the rect check. 'bubble': the green checks, then the host waits for the "
    "game's emoji table and says the chat drill's cue, client 1 says the chat drill's bubble line, and when the bubble over "
    "the plate is drawn past its pop-in the host takes nameplate_drill_bubble.png and says 'rig: VERDICT nameplate-bubble "
    "PASS' if the bubble holds an emote, an emote with an effect and an animated run (chat_bubble_rich_off must FAIL it). "
    "Writes nothing but the screenshots, except 'styles' (the styles arm, instead of the green one): once the host stands beside client 1 and "
    "its head has stood still, it walks twelve entries (minimal, hud, terminal, classic, custom with every element on and the health a "
    "bar, unknown_health: custom with a health row no parser knows, which must show Minimal's hurt health, and six place_* entries of "
    "custom for the health's position, judged by the rects of the plate's lines) at the client's own health and "
    "again at 35 health, 62 hunger and 80 sleep once client 1 sets them on the host's cue and its hurt flash is over. For each it "
    "writes the style rows, waits for the plate to be rebuilt to that spec, laid out and caught up, and checks the elements the style "
    "names, the health element's kind and value, the stat numbers and (hurt) the health text's colour, then takes "
    "nameplate_<style>.png or nameplate_<style>_hurt.png. Over the first style's standing plate it sets the style Off, under which "
    "the engine must say the plate has left the viewport, then that style again, under which the plate must stand again; either "
    "failing ends the walk there. 'styles_off_ignored' (developer red arm, never set) is that walk with the plates drawn on "
    "under Off, and expects FAIL at the Off step. A last step turns the parser's seam to answer off for unknown_health and "
    "the same check must refuse that plate. A failed style logs its line and the walk goes on; one verdict, 'rig: VERDICT "
    "nameplate-styles PASS' or FAIL naming every failed style; a style whose plate never stands is INVALID. The rows go back "
    "to their defaults on every outcome. 'hold' (instead of the green one): the host hands client 1's HUD plate a head of its own "
    "and slides it and then its distance scale, where the away picture and the food number must keep their place from the nick "
    "between scale steps; then, with that head 40 px from the top, from the left edge, and small (scale 0.6) 12 px from the top, "
    "where the body's top must stand at the screen's margin, client 1 says a long line and the plate's lines must stand still "
    "before, under and after the bubble, which stays on the screen "
    "(nameplate_hold_bubble.png); then client 1 turns to the host and its puppet wears Dr. Kel, the Omega and Krampus kerfurs "
    "and the scientists in turn, each plate above the top of its mesh at the lift the formula gives (nameplate_hold_<skin>.png; "
    "the converted scientists carry Dr. Kel's bounds, so their pictures judge them); "
    "'rig: VERDICT nameplate-hold PASS', FAIL at the first failed check.")
CFG_ENUM(nameplate_hold_red, "nameplate_hold_red", "dev", "off", "off|fraction|bubble|lift", "VOTVCOOP_NAMEPLATE_HOLD_RED",
    "Developer red arm of nameplate_drill=hold, never set: fraction places the plate at the fraction of a pixel it is asked at "
    "(expects FAIL in the slide), bubble holds the plate on the screen by its root, chat bubble included (expects FAIL under the "
    "bubble), lift stands every skin's plate 33 cm over its head (expects FAIL in the skins leg).")
CFG_FLAG(selftest_break_plate_style, "selftest_break_plate_style", "dev", false, "VOTVCOOP_SELFTEST_BREAK_PLATE_STYLE",
    "Red arm of the plate spec selftest: the Terminal preset's health token is changed before the round trip, so the check "
    "that compares the parse with the table must fail.")
