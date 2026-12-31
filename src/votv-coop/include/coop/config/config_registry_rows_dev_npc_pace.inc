// coop/config/config_registry_rows_dev_npc_pace.inc -- the [dev] rows of the creature copies' pace drill and its red
// arms. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list.
// The entry forms are config_registry_rows.inc's.

CFG_FLAG(npc_pace_drill, "npc_pace_drill", "dev", false, "VOTVCOOP_NPC_PACE_DRILL",
    "Drill, how often a creature's copy is moved; set on the host and ONE client, and VOTVCOOP_CAN_DIR on both. The host "
    "walks twenty kerfurs past the client's player and then 150 m off: a near copy must be moved every frame, a far one at "
    "most every third, and every frame once the client zooms on it or looks from its place, and it must end at the host's place. The time the copies took a frame is said for each walk. Ends on "
    "'rig: VERDICT npc-pace'. Red arms on the client: npc_pace_off and npc_pace_from_body. It MUTATES the world.")
CFG_FLAG(npc_pace_off, "npc_pace_off", "dev", false, "VOTVCOOP_NPC_PACE_OFF",
    "Red arm of npc_pace_drill, on the client: every creature's copy is moved every frame, however far.")
CFG_FLAG(npc_pace_from_body, "npc_pace_from_body", "dev", false, "VOTVCOOP_NPC_PACE_FROM_BODY",
    "Red arm of npc_pace_drill, on the client: the pace is measured from this player's body, and a zoom counts for "
    "nothing (FAIL on the zoom walk).")
