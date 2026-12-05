// coop/config/config_registry_rows_dev_joint.inc -- the [dev] rows of the joint lane (coop/props/joint_sync): its drill and
// one red arm per mechanism. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(joint_drill, "joint_drill", "dev", "off", "off|weld|strut|glue|bottle|join|forged", "VOTVCOOP_JOINT_DRILL",
    "Drill (the host and client 1 the same value; three players, client 2 joining after slot 1; VOTVCOOP_CAN_DIR): a weld, "
    "a strut and a glue point are the host's. The host drops cinder blocks in front of itself; every verdict is 'rig: VERDICT "
    "joint-<arm> PASS|FAIL|INVALID', decided at the host's judgement or at the host's marker behind its own words, a bound "
    "passing saying INVALID. weld: client 1 welds one block to another by the weld's own call; its weld is taken down and "
    "asked, the host welds, and client 1 must hold the host's weld. strut: client 1 takes a strut maker, aims at a block and "
    "releases it with another block as its first end; the release is refused and asked, the host makes the strut and client 1's "
    "copy must be tied to both blocks. glue: the host's glue bottle, its nozzle set inside a block, glues it; client 1's bottle "
    "copy set the same way glues nothing, and client 1 must hold the host's one point. bottle: client 1 takes a glue bottle and "
    "sets its copy of a block on the nozzle; its point is taken away and asked, the host makes it, and both hold that one "
    "point. join (client 2 also "
    "VOTVCOOP_JOINT_DRILL=join): the host welds, struts and glues before client 2's world is ready; client 2 must show all "
    "three. forged: client 1 walks away and sends asks the judge must refuse (fields out of range, a prop not here, a far weld, "
    "a strut with no maker in hand, a glue point with no bottle in hand); each reason is counted and nothing is made. Reds: "
    "joint_weld_ask_off, joint_gst_ask_off, joint_glue_tick_off, joint_glue_ask_off (client 1), joint_weld_born_off, "
    "joint_gst_tie_off, joint_glue_born_off, joint_join_off, joint_judge_off (the host).")
CFG_FLAG(joint_weld_ask_off, "joint_weld_ask_off", "dev", false, "VOTVCOOP_JOINT_WELD_ASK_OFF",
    "Developer red arm of the joint drill's weld arm (the CLIENT): never set. A weld is taken down and not asked, so the host "
    "welds nothing and the drill must say FAIL.")
CFG_FLAG(joint_weld_born_off, "joint_weld_born_off", "dev", false, "VOTVCOOP_JOINT_WELD_BORN_OFF",
    "Developer red arm of the joint drill's weld arm (the HOST): never set. A weld is sent to no peer, so the asker's own weld, "
    "taken down at its gate, never comes back and the drill must say FAIL.")
CFG_FLAG(joint_gst_ask_off, "joint_gst_ask_off", "dev", false, "VOTVCOOP_JOINT_GST_ASK_OFF",
    "Developer red arm of the joint drill's strut arm (the CLIENT): never set. A strut maker's release is refused and not "
    "asked, so the host makes no strut and the drill must say FAIL.")
CFG_FLAG(joint_gst_tie_off, "joint_gst_tie_off", "dev", false, "VOTVCOOP_JOINT_GST_TIE_OFF",
    "Developer red arm of the joint drill's strut arm (the HOST): never set. A strut's tie is sent to no peer, so the client's "
    "copy stands untied and the drill must say FAIL.")
CFG_FLAG(joint_glue_born_off, "joint_glue_born_off", "dev", false, "VOTVCOOP_JOINT_GLUE_BORN_OFF",
    "Developer red arm of the joint drill's glue arm (the HOST): never set. A glue point is sent to no peer, so the client "
    "holds none and the drill must say FAIL.")
CFG_FLAG(joint_glue_tick_off, "joint_glue_tick_off", "dev", false, "VOTVCOOP_JOINT_GLUE_TICK_OFF",
    "Developer red arm of the joint drill's glue arm (the CLIENT): never set. A glue bottle copy's tick runs on the client, so "
    "its copy glues a point of its own beside the host's and the drill must say FAIL.")
CFG_FLAG(joint_glue_ask_off, "joint_glue_ask_off", "dev", false, "VOTVCOOP_JOINT_GLUE_ASK_OFF",
    "Developer red arm of the joint drill's bottle arm (the CLIENT): never set. A point the client's own bottle leaves is "
    "taken away and not asked, so the host makes none and the drill must say FAIL.")
CFG_FLAG(joint_join_off, "joint_join_off", "dev", false, "VOTVCOOP_JOINT_JOIN_OFF",
    "Developer red arm of the joint drill's join arm (the HOST): never set. A joiner is told no weld, strut or glue point at "
    "its world-ready, so it shows none and the drill must say FAIL.")
CFG_FLAG(joint_judge_off, "joint_judge_off", "dev", false, "VOTVCOOP_JOINT_JUDGE_OFF",
    "Developer red arm of the joint drill's forged arm (the HOST): never set. The judge checks no reach and no maker in the "
    "hand, so a forged weld of far blocks runs and the drill must say FAIL.")
