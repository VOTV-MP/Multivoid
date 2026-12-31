// coop/config/config_registry_rows_dev_swinger.inc -- the [dev] rows of the swinger and two-hands drills (what a dragged
// hinge door shows on the other peers) and of the child release drill. Included by config_registry_rows_dev.inc at the
// place the first row stood, as _dev_nb.inc is, so the rows keep their place in every expansion of the list. The entry
// forms are config_registry_rows.inc's.

CFG_ENUM(swinger_drill, "swinger_drill", "dev", "off", "off|measure|observe|rejoin", "VOTVCOOP_SWINGER_DRILL",
    "Drill (host and clients): what a dragged hinge door shows on the other peers. measure: the host and "
    "the acting client. The client walks to a non-lockable lid its NavMesh reaches, one whose game Key differs "
    "between processes first, grabs it through the player's own grab chain and feeds the player's "
    "input_mouseXY dispatcher, the delta doubling to a cap on each of four signs in turn until its own door "
    "has turned 15 degrees (a lid's spring holds it at its open limit); no sign moving it ends the run "
    "INVALID. It lets go, and once the door has come to rest says in the lobby chat where it rests. observe: "
    "a second client, which only watches. A watching peer prints PASS when its copy of the door turned at "
    "least 10 degrees during the drag and, at rest, lies within 3 degrees and 5 cm of the client's, else "
    "FAIL, and says whether the lid's game Key matched. Every peer prints a baseline line per lid, then "
    "every 250 ms a sample line for each lid that moved. Lines tagged [SWING-DRILL]; the client's DONE "
    "line ends its part, after the host's verdict. rejoin: measure, whose client ends its first life on \"client LIFE DONE\"; "
    "the host says in the chat, as each client becomes world-ready, go (no verdict yet) or rest (its verdict's door, "
    "where it rests); the client waits for that word before it picks a lid, and on rest drags nothing and judges its copy of "
    "the lid against the host's (PASS within 3 degrees and 5 cm); \"rejoin DONE\" ends it.")
CFG_ENUM(swinger_drill_red, "swinger_drill_red", "dev", "off", "off|no_parent_claim", "VOTVCOOP_SWINGER_DRILL_RED",
    "Developer red arm: never set. no_parent_claim (the acting client): a dragged swinger's parent prop is not "
    "claimed for the prop syncer, so the measure arm's host must FAIL on the parent synced test (0 rows).")
CFG_FLAG(child_release_drill, "child_release_drill", "dev", false, "VOTVCOOP_CHILD_RELEASE_DRILL",
    "Drill (BOTH peers; one client): a let-go door whose prop stands still under an open stream goes back to its own physics. "
    "The host stands a microwave, keeps its stream open, takes its door by the hand and lets it go; the client says what let its "
    "copy of the door go. rig: VERDICT child_release PASS when that was the microwave standing still, FAIL when it was the ten "
    "second bound, INVALID when the scene could not be made. Red: child_still_off (client).")
CFG_FLAG(child_still_off, "child_still_off", "dev", false, "VOTVCOOP_CHILD_STILL_OFF",
    "Developer red arm of the child release drill (the CLIENT): never set. A let-go door does not go when the prop it hangs on "
    "stands still, only with that prop's stream or at the bound: the drill must say FAIL.")
CFG_ENUM(two_hands_drill, "two_hands_drill", "dev", "off", "off|run", "VOTVCOOP_TWO_HANDS_DRILL",
    "Drill (host and two clients): what a door two players pull shows on the host. Two players hold one door only when "
    "both take it at nearly the same moment, so the run needs net.fakelag_ms (150 on every peer). The client of slot 2 "
    "walks to a non-lockable door that turns only by hand and aims at it, the client of slot 1 aims at the same one, and both "
    "take it through the player's own grab chain on the host's go; slot 2 drags nothing, slot 1 drags it until it has "
    "turned 15 degrees. Grabs that did not cross, or a resting hand's door that turned 5 degrees, are INVALID. The "
    "host then samples its copy up to 60 times while both drive it and their poses are 15 degrees or more apart: FAIL "
    "at the first sample not nearer the moving hand, PASS when all 60 are. After a PASS slot 1 lets go, then slot 2, "
    "and the host logs where the copy stands and whether it simulates. Lines tagged [TWO-HANDS]; the host's \"host "
    "DONE\" ends it.")
CFG_ENUM(two_hands_red, "two_hands_red", "dev", "off", "off|put_back", "VOTVCOOP_TWO_HANDS_RED",
    "Developer red arm: never set. put_back (the host): a door two drives write is put back by the hand at rest as "
    "before, so the two-hands drill must FAIL.")
