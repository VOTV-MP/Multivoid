// coop/config/config_registry_rows_dev_prop_act_verb.inc -- the [dev] rows of the state families' drill (the treasure chest and the
// bee box on coop/props/prop_act_families): its red arms. Included by config_registry_rows_dev_siblings.inc after the churn rows, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(prop_act_hostrun_pre_off, "prop_act_hostrun_pre_off", "dev", false, "VOTVCOOP_PROP_ACT_HOSTRUN_PRE_OFF",
    "Developer red arm of the chest and hive drill's chest arm (the CLIENT): never set. A client's open or gold of a treasure chest "
    "is not asked of the host: the game's own body runs on its copy, so no request reaches the host and the host's chest never "
    "moves, and the drill must say FAIL (the open never reached the host).")
CFG_FLAG(prop_act_commit_off, "prop_act_commit_off", "dev", false, "VOTVCOOP_PROP_ACT_COMMIT_OFF",
    "Developer red arm of the chest and hive drill's hive arm (the HOST): never set. A client's committed bees or honey writes "
    "nothing on the host's bee box, so the witness's copy never changes and the drill must say FAIL (the witness's copy did not "
    "take the commit).")
CFG_FLAG(prop_act_grant_twice, "prop_act_grant_twice", "dev", false, "VOTVCOOP_PROP_ACT_GRANT_TWICE",
    "Developer red arm of the chest and hive drill's race arm (the HOST): never set. The check that a target another slot has "
    "reserved is refused is skipped, so a second asker's bees are granted too and the hive is paid twice, and the drill must say "
    "FAIL (the hive was paid twice).")
CFG_FLAG(prop_act_reach_off, "prop_act_reach_off", "dev", false, "VOTVCOOP_PROP_ACT_REACH_OFF",
    "Developer red arm of the chest and hive drill's far arm (the HOST): never set. A request out of the sender's reach is judged "
    "as in reach, so an open forged from far away runs on the host's chest and the drill must say FAIL (the forged open opened "
    "the chest).")
CFG_FLAG(prop_act_state_off, "prop_act_state_off", "dev", false, "VOTVCOOP_PROP_ACT_STATE_OFF",
    "Developer red arm of the chest and hive drill's census arm (the HOST): never set. A change of a state family's prop is told to "
    "no client, so the witness's copies stay as they were and the drill must say FAIL (a copy did not take the host's state).")
CFG_FLAG(prop_act_snapshot_off, "prop_act_snapshot_off", "dev", false, "VOTVCOOP_PROP_ACT_SNAPSHOT_OFF",
    "Developer red arm of the chest and hive drill's join arm (the HOST): never set. A joiner is sent no state of the state "
    "families' props at its ready edge, so its chest stays shut and its hive empty, and the drill must say FAIL (the joiner's copy "
    "did not take the host's state).")
CFG_FLAG(prop_act_client_writers_on, "prop_act_client_writers_on", "dev", false, "VOTVCOOP_PROP_ACT_CLIENT_WRITERS_ON",
    "Developer red arm of the verb drill's nest and dodecahedron legs (the CLIENT): never set. A client's copy of a wasp nest or a "
    "dodecahedron runs the bodies that write the host's state (the nest's hitted and enterWater, the dodecahedron's activate), so "
    "its own call wakes it and the drill must say FAIL (the client's own call was not cancelled).")
CFG_ENUM(prop_act_verb_drill,"prop_act_verb_drill", "dev", "off", "off|chest|hive|race|far|census|join", "VOTVCOOP_PROP_ACT_VERB_DRILL",
    "Drill (the host and BOTH clients, the same value; run with the rig's --observer, the join arm with --rejoin): a treasure "
    "chest's and a bee box's verbs and state are the host's, on prop_act. The host spawns a chest and a bee box ahead of its "
    "player; the first client (the asker) is walked to them by the director and presses the game's own verbs, the second (the "
    "witness) is the copy that is judged. chest: the asker's open and gold run on the host (its lid open, its gold gone, the "
    "shared points up by 5000) and the witness's copy equals the host's: rig: VERDICT actverb-chest. hive: the asker's bees and "
    "honey are granted, replayed and committed, the witness's copy equal to the host's after each: actverb-hive. race: the "
    "asker's grant is kept unanswered while the witness asks the same hive: refused as reserved, the grant run once: "
    "actverb-race. far: the asker, 2000 cm away, asks for an open: refused for reach, the lid shut: actverb-far. census: the "
    "host changes each state family's prop once and the witness's copies equal its own, live: actverb-census. join: the host "
    "opens the chest and fills the hive before the joiner's cut, and the joiner's copies take its exact state in the snapshot: "
    "actverb-join. Reds: prop_act_hostrun_pre_off (chest), prop_act_commit_off (hive), prop_act_grant_twice (race), "
    "prop_act_reach_off (far), prop_act_state_off (census), prop_act_snapshot_off (join).")
