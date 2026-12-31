// coop/config/config_registry_rows_dev_kerfur.inc -- the [dev] rows of the kerfur drills (the menu turn-on, the
// disc-carrying conversion, the Kerfus's settle and throw, the Omega's serve), moved in their order. Included by
// config_registry_rows_dev.inc where they stood, so each row keeps its place in every expansion of the list. The
// entry forms are config_registry_rows.inc's.

CFG_FLAG(kerfur_menu_drill, "kerfur_menu_drill", "dev", false, "VOTVCOOP_KERFUR_MENU_DRILL",
    "Drill (HOST): once a client's join is over, spawn a kerfur, turn it off "
    "by its verb, then turn the prop back on through the menu event a press dispatches, where the "
    "verb runs nested inside a watched body. Prints the kerfur form assembler's order counters.")
CFG_ENUM(kerfur_convert_drill, "kerfur_convert_drill", "dev", "off", "off|omega|gamer|col|alone",
    "VOTVCOOP_KERFUR_CONVERT_DRILL",
    "Drill of the kerfur's turn_off and turn-on. omega, gamer, col (every peer: host and one guest): the host spawns "
    "that kind, the guest turns it off and presses its box, then the host does; each turn-on leaves one creature "
    "under the same kerfur id. omega adds the carried disc and an Asmodena box that does not burn. alone (the host, "
    "no guest): a gamer kerfur off and on. The host says 'rig: VERDICT kerfur-convert PASS|FAIL|INVALID'.")
CFG_FLAG(kerfur_inline_off, "kerfur_inline_off", "dev", false, "VOTVCOOP_KERFUR_INLINE_OFF",
    "Developer red arm: never set. The turn-on that two kerfur boxes make inside their own actionOptionIndex is not "
    "watched. kerfur_convert_drill=gamer must then end FAIL.")
CFG_FLAG(kerfus_drill, "kerfus_drill", "dev", false, "VOTVCOOP_KERFUS_DRILL",
    "Drill (BOTH peers): the host stays put; the client presses the plain kerfur (the Kerfus) on, walks to "
    "a point 15 m off and 10 m from the host, and the Kerfus must settle by the client, not the host; "
    "then the host possesses it, the client walks back once the haunting's energy pin shows, and the Kerfus "
    "must go off away from where it settled. A world with no Kerfus is given one. '[KERFUS-DRILL] client DONE "
    "PASS|FAIL' ends it; '[KERFUS-DRILL] INVALID' is a step that could not run.")
CFG_ENUM(zero_gravity_drill, "zero_gravity_drill", "dev", "off", "off|look|join|circle|alone",
    "VOTVCOOP_ZERO_GRAVITY_DRILL",
    "Drill of the zero gravity event. Each peer logs where every shared prop within 100 m of the bed is, by element id, "
    "to compare. look: both stand at the bed and the host fires it; no verdict, '[AGRAV] host DONE' ends it. join: the "
    "host fires as a guest arrives, who then walks and throws. circle: the host stays far from the bed; the guest's "
    "circle, photos, and the trasher. alone: a host with no guest. These three end 'rig: VERDICT zero-gravity-<arm>'.")
CFG_FLAG(zero_gravity_shots, "zero_gravity_shots", "dev", false, "VOTVCOOP_ZERO_GRAVITY_SHOTS",
    "With zero_gravity_drill: each peer writes up to 40 pictures of its own view while the props float, a second apart, "
    "as agrav-<host or client>-<n>.png among the mod's pictures. Not in a run that reads frame times.")
CFG_FLAG(kerfus_throw_drill, "kerfus_throw_drill", "dev", false, "VOTVCOOP_KERFUS_THROW_DRILL",
    "Drill (BOTH peers): the host grabs the plain kerfur (the Kerfus) and lets it go or throws it, three times "
    "off and three on, and grabs it once more; then the client grabs it twice. Each peer says whether its Kerfus "
    "stayed one body: the copy where the host's hand has it, its centre of mass on the body, its welded "
    "navigation pawn where the body carries it. The rig client joins at the base. '[KERFUS-THROW] host DONE "
    "PASS|FAIL' ends it; '[KERFUS-THROW] INVALID' is a step that could not run.")
CFG_FLAG(kerfur_serve_drill, "kerfur_serve_drill", "dev", false, "VOTVCOOP_KERFUR_SERVE_DRILL",
    "Drill (BOTH peers): the host spawns a kerfur Omega, takes a red disc in hand and stays put; the client's "
    "first command is get_reports, and the host's disc must stay in its hand with the Omega holding none, back "
    "in the follow state; the client then commands follow and walks to a point 15 m from the host that a route "
    "reaches, and the Omega must settle by it in the follow state (the client's 'leg A' line); then the client "
    "commands idle, the host runs the kill verb, and the murderous Omega must go for the host. The drill ends "
    "on 'rig: VERDICT kerfur-serve PASS|FAIL|INVALID' (INVALID is a step that could not run).")
CFG_FLAG(kerfur_command_gate_off, "kerfur_command_gate_off", "dev", false, "VOTVCOOP_KERFUR_COMMAND_GATE_OFF",
    "Developer red arm: never set. On a client the seat on the Omega's actionName runs every action, so a "
    "relayed radial command (follow, idle, patrol, fix servers, get reports, fix transformers, take the object) "
    "runs on the client's own copy and is not asked of the host: no 'taken at the seat' line, no command sent, "
    "and the client's disc is destroyed by its own get_reports. The host's side is unchanged. The serve drill's leg D "
    "must then end FAIL, its own copy having run the verb.")
CFG_ENUM(omega_red, "omega_red", "dev", "off", "off|row|looks|ask|held|order|give|box", "VOTVCOOP_OMEGA_RED",
    "Developer red arms of a kerfur Omega's copy: never set. row: a guest's copy of the Omega runs its graph as a "
    "plain copy did, its row not applied. looks: the copy is written none of the Omega's looks but its "
    "colour. ask: a guest's pick of a box's colour paints its own copy, unasked. held: the copy is not shown what "
    "its kerfur holds. order: a held prop's bind reaches the copy after the look, so the wait runs. give: a guest's "
    "take-back drops the kerfur's item on the host and gives it to nobody. box: a guest may pocket a container before its contents were sent to it.")
CFG_ENUM(kerfur_colour_drill, "kerfur_colour_drill", "dev", "off", "off|on|show|held|strike|alone",
    "VOTVCOOP_KERFUR_COLOUR_DRILL",
    "Drill (BOTH peers, the same value): a guest sees the host's kerfur. An Omega's copy is refused its "
    "BeginPlay; the colour of a box and of its creature is the same after the host's pick, the guest's pick, a "
    "turn-off and a rejoin; the coloured Kerfus takes both picks and keeps its colour over the rejoin; refused picks "
    "change nothing; the looks cross; a copy's end takes its face. It ends on "
    "'rig: VERDICT kerfur-colour PASS', FAIL with the leg and both values, or INVALID for a step that did not come. "
    "show: at the live looks both players look at the coloured kerfur and stay, for a picture; no verdict. "
    "held: what a kerfur holds, on both peers, with the same rejoin: the host takes, moves and takes back a disc; a "
    "guest gives its marked disc and takes it back; the host's own press takes; the kerfur's end leaves one disc; a "
    "filled box and a cheese go through a kerfur into the guest's inventory. The same verdict lines. "
    "alone: a host with no guest gives its kerfur a disc and takes it back. "
    "strike: a guest strikes its copy of an Omega once with an axe; PASS when the host's kerfur ends and every "
    "piece it drops stands on both peers, FAIL when the host answers the hit and the kerfur is as before.")
