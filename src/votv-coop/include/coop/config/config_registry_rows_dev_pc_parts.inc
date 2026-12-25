// coop/config/config_registry_rows_dev_pc_parts.inc -- the [dev] rows of the base computer's loose parts
// (coop/props/named_child, coop/interactables/laptop_parts_reset): their drill (coop/dev/pc_parts_drill) and the red
// arms. Included by config_registry_rows.inc among the [dev] rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(pc_parts_drill, "pc_parts_drill", "dev", "off", "off|run|resets|late|pairs|rest|held|alone|woken|gone",
    "VOTVCOOP_PC_PARTS_DRILL",
    "Drill, the base computer's loose parts; set on BOTH peers, one client. run: the client and the host carry, throw, "
    "and reset the parts, the client asks a cut, a sale and a destroy of the keyboard and presses the "
    "remover on it, which the host must refuse, the client leaves holding one and the host resets alone; the two copies "
    "of each part are compared. rest: the host puts the case and the keyboard down, the client puts the mouse down and "
    "throws it, wherever that leaves them, then a reset, four times; the copies must rest alike, and after "
    "each reset the client must hold the five, and no other prop, at rest by the lock, or under a row while "
    "the host's is still open. held: the host keeps the "
    "case in its hand and the client must take the mouse, whose row that hold keeps open. "
    "resets: the host moves the case and the client resets, eight times. late "
    "(with mp.py smoke --client-after \"pc-parts-drill: host staged\"): the host moves the keyboard and holds the case "
    "before the client joins, and 30 s after its world is up the joiner's five are compared with the host's and none may "
    "have drifted. pairs (a host alone): the case and the ZIP slot on it are switched off and on, a few ticks apart, and "
    "the slot must stay on the case and weigh on it. alone (a host alone): the host carries the case off and resets, "
    "sixteen times, to learn whether the game itself leaves a part off home. woken: the host sets the "
    "body of the resting keyboard moving with no hand; a row must open and the copies must agree (red: part_wake_off). "
    "gone (the client after \"pc-parts-drill: host staged\", as late): the host destroys the speaker before the client "
    "joins and the mouse with the client there, and has a big garbage bin it made take the keyboard and give it back; the "
    "guest must lose what the host lost and get the prop out of the bin as a loose prop under the host's key. "
    "Ends on 'rig: VERDICT pc-parts PASS|FAIL|INVALID'; a time bound only says INVALID.")
CFG_STRING(pc_parts_red, "pc_parts_red", "dev", "", "VOTVCOOP_PC_PARTS_RED", false,
    "Developer red arm of the computer's loose parts: never set. noname (the host) names and enrols none of the five "
    "parts, so no row names one and the guest's join takes all five. miss (a joiner, set from its launch) "
    "never names the speaker, so it refuses the host's row for it. nointent (the client) runs the settings screen's "
    "reset on its own machine only. nocoast (the host) streams no part after its own reset. remover (the host) leaves "
    "out its test that keeps a guest's remover off a part, so the drill's remover step fails. destroy, cut and sale (the "
    "host) leave out the test that refuses a guest's destroy, saw cut or coin gun sale of one, and the same step fails. "
    "pairs (the pairs arm) leaves a body its old contact pairs when it is switched on. hand (the host, the run arm) judges "
    "the host's reset with the mouse in the client's hand too, so the guest's stream moves a part the reset put home. "
    "gonequiet (the host) tells nobody that it destroyed a part. untracked (a joiner) leaves its own parts out of the "
    "join's sweep. binkey (the host) leaves the part's key on the prop that comes out of the garbage bin.")
CFG_FLAG(part_wake_off, "part_wake_off", "dev", false, "VOTVCOOP_PART_WAKE_OFF",
    "Developer red arm (host): never set. The host opens no row for a part of the computer that wakes by itself "
    "(coop/props/part_wake), so a guest's copy stays held where it stood while the host's part moves.")
