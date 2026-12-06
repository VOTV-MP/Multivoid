// coop/config/config_registry_rows_dev_prop_act_verb.inc -- the [dev] rows of the state families' drill (the treasure chest and the
// bee box on coop/props/prop_act_families): its red arms. Included by config_registry_rows_dev_siblings.inc after the churn rows, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(prop_act_hostrun_pre_off, "prop_act_hostrun_pre_off", "dev", false, "VOTVCOOP_PROP_ACT_HOSTRUN_PRE_OFF",
    "Developer red arm of the chest and hive drill's chest arm (the CLIENT): never set. A client's open or gold of a treasure chest "
    "is not asked of the host: the game's own body runs on its copy, so no request reaches the host and the host's chest never "
    "moves, and the drill must say FAIL (the open never reached the host). The crate arm's press asks nothing but its user leg still "
    "runs, and the host's alarm stays 0.")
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
    "Developer red arm of the chest and hive drill's census arm and the crate arm (the HOST): never set. A change of a state family's "
    "prop is told to no client, so the witness's copies (the crate arm's asker) stay as they were and the drill must say FAIL (a "
    "copy did not take the host's state).")
CFG_FLAG(prop_act_snapshot_off, "prop_act_snapshot_off", "dev", false, "VOTVCOOP_PROP_ACT_SNAPSHOT_OFF",
    "Developer red arm of the chest and hive drill's join arm (the HOST): never set. A joiner is sent no state of the state "
    "families' props at its ready edge, so its chest stays shut and its hive empty, and the drill must say FAIL (the joiner's copy "
    "did not take the host's state).")
CFG_FLAG(prop_act_client_writers_on, "prop_act_client_writers_on", "dev", false, "VOTVCOOP_PROP_ACT_CLIENT_WRITERS_ON",
    "Developer red arm of the verb drill's nest, dodecahedron and crate legs (the CLIENT): never set. A client's copy of a wasp nest, "
    "a dodecahedron or an arir crate runs the bodies that write the host's state (the nest's hitted and enterWater, the "
    "dodecahedron's activate, the crate's entry 2269), so its own call wakes it or sets its alarm and the drill must say FAIL (the "
    "client's own call was not cancelled).")
CFG_ENUM(prop_act_verb_drill, "prop_act_verb_drill", "dev", "off", "off|chest|hive|race|far|census|join|nest|dodec|rune|crate", "VOTVCOOP_PROP_ACT_VERB_DRILL",
    "Drill (the host and BOTH clients, the same value; run with the rig's --observer, the join arm with --rejoin): a treasure "
    "chest's and a bee box's verbs and state are the host's, on prop_act. The host spawns a chest and a bee box ahead of its "
    "player; the first client (the asker) is walked to them by the director and presses the game's own verbs, the second (the "
    "witness) is the copy that is judged. chest: the asker's open and gold run on the host (its lid open, its gold gone, the "
    "shared points up by 5000) and the witness's copy equals the host's: rig: VERDICT actverb-chest. hive: the asker's bees and "
    "honey are granted, replayed and committed, the witness's copy equal to the host's after each: actverb-hive. race: the "
    "asker's grant is kept unanswered while the witness asks the same hive: refused as reserved, the grant run once: "
    "actverb-race. far: the asker, 2000 cm away, asks for an open: refused for reach, the lid shut: actverb-far. census: the "
    "host changes each state family's prop once and the witness's copies equal its own, live: actverb-census. join: the host "
    "opens the chest and fills the hive before the joiner's cut, and the joiner's copies take its exact state in the snapshot, "
    "the nest, the dodecahedron (woken), the rune and the arir crate (mid-alarm: its cue on and no stop sound) included: actverb-join. nest, dodec and rune "
    "(the asker alone, no witness): the host spawns one prop; nest: the host's own hitted wakes it and the asker's copy takes "
    "state 1 with its cloud on, the host's enterWater puts it out and the copy takes 0, and the asker's own hitted is cancelled "
    "on its copy: actverb-nest. dodec: the host's activate wakes it and the copy takes state 1 with its glow on and its tick "
    "off, and the asker's own activate is cancelled: actverb-dodec. rune: the host seeds it active, the asker grabs it at the "
    "director's stand, the host's rune reads inactive and the copy takes 0: actverb-rune. crate (the asker alone): the host "
    "spawns an arir crate; the asker presses it at the director's stand, its own entry 2269 is cancelled and its user leg "
    "(resume 1066) runs on its copy, the host runs the alarm (entry 1955: its alarm set, a slapper or tank shooter born), the "
    "copy takes alarm 1 with its cue on and, at the host's clear, 0 with the cue off and the stop sound played: actverb-crate. Reds: "
    "prop_act_hostrun_pre_off (chest, rune, crate), prop_act_commit_off (hive), prop_act_grant_twice (race), prop_act_reach_off "
    "(far), prop_act_state_off (census, nest, dodec, crate), prop_act_snapshot_off (join), prop_act_client_writers_on (nest, "
    "dodec, crate).")
CFG_ENUM(pd_measure, "pd_measure", "dev", "off", "off|nest|bottle|skull|bench", "VOTVCOOP_PD_MEASURE",
    "Measure (the host and the first client, the same value; no verdict): what the HOST's own copy of a prop yields when the host "
    "runs the damage on it, as a container's break does, and what reaches the client. The host spawns the prop 3 m before its "
    "player, waits for the client's copy to bind, then runs each step in a 5 s window and logs `[PD-MEASURE]` lines: the actors "
    "born (class, the spawn's source, place), the prop's state after the call (live, health, the nest's awake byte) and the state "
    "writes told; the client logs the same window as `c1 <tag> SAW` lines. nest: a non-lethal then a lethal impactDamage. bottle: "
    "a lethal impactDamage. skull: a non-lethal fireDamage, then ignite(60) unless fire alone birthed the wendigo, then a lethal "
    "fireDamage if it is still there. bench: a lethal impactDamage on a plain prop, the control. The run ends at the host's "
    "`[PD-MEASURE] <tag> MEASURED` line; only a client that never binds the prop says `rig: VERDICT pd-measure INVALID`.")
CFG_ENUM(crate_measure, "crate_measure", "dev", "off", "off|host|client|userleg", "VOTVCOOP_CRATE_MEASURE",
    "Measure (the host and the first client, the same value; no verdict): the arir crate's alarm run alone. The host spawns "
    "`prop_arirContainer_v2_C` 3 m before its player and the client binds its copy. host: the host calls the crate's ubergraph at "
    "entry 1955 (the alarm leg, no player read) on its own copy and logs `[CRATE-MEASURE]` lines: each entry the graph reaches with "
    "the `alarm` field, every actor born in the first 2 s (class, place), the alarm cue's IsActive at 0.2 s and 11 s, the host's "
    "control rotation before and 0.5 s after (a change is the jerk), and `host MEASURED alarm=<a> born=<n> jerk=<0|1> off_at=<s>`. "
    "client: the client is walked to its copy by the director and presses the game's own actionOptionIndex, and logs the entries "
    "its copy's graph runs, its own control rotation and its births, ending `client MEASURED entries=<list> jerk=<0|1> born=<n>`. "
    "userleg: the client presses the same verb but the gate cancels the crate's graph at entry 2269, and the client then calls entry "
    "2216 (the presser's leg: sparks, the camera's jerk, dropGrabObject, punch) alone, ending `userleg MEASURED entries=<list> alarm=<a> "
    "jerk=<0|1> born=<n>`. "
    "The run ends at that line; only a copy that never binds says `rig: VERDICT crate-measure INVALID`. Not with "
    "prop_act_verb_drill or pd_measure: all three read the marker tag kPropActVerb.")
