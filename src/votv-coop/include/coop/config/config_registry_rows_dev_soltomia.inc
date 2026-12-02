// coop/config/config_registry_rows_dev_soltomia.inc -- the [dev] rows of the garage Soltomia lane: its drill and its two red
// arms. Included by config_registry_rows_dev_siblings.inc after the roach rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(soltomia_drill, "soltomia_drill", "dev", "off", "off|show|join", "VOTVCOOP_SOLTOMIA_DRILL",
    "Drill (BOTH peers, default off; run with mp.py smoke on a fresh host world, ending on rig: VERDICT soltomia-drill PASS, "
    "FAIL or INVALID): the garage Soltomia is the host's and its copy stands on the client. The host fires soltoClean by the "
    "event menu's seam and is walked into the Soltomia's box by the director. show: the client's copy stands within 50 cm and "
    "5 degrees of the host's Soltomia; the host walks out of the box and back in and the client still holds one copy and "
    "ignored no show; the host opens the garage door by its own press, and at the host's Soltomia's end the client's copy "
    "is gone, its throw's prop was ended, and it holds the host's one sponge. join: the host shows the Soltomia and the "
    "client leaves (set --rejoin with --rejoin-marker \"soltomia-drill: CLIENT leaving\"); once the rejoined client's world "
    "is ready the host asks for its copy, which must stand at the host's place and yaw. It MUTATES the world (the event "
    "spawns the Soltomia, the ATV is moved, the garage door shuts and opens).")
CFG_FLAG(soltomia_send_off, "soltomia_send_off", "dev", false, "VOTVCOOP_SOLTOMIA_SEND_OFF",
    "Developer red arm of the Soltomia drill (host): never set. The host's Soltomia sends no show and no opened (EventCue "
    "110-112) from its box and its door, so show must say FAIL at the client's first answer: it holds no copy.")
CFG_FLAG(soltomia_join_off, "soltomia_join_off", "dev", false, "VOTVCOOP_SOLTOMIA_JOIN_OFF",
    "Developer red arm of the Soltomia drill (host): never set. The host sends a joiner no Soltomia at its ready edge, so "
    "join must say FAIL: the rejoined client holds no copy.")
