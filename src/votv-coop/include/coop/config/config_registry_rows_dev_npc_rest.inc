// coop/config/config_registry_rows_dev_npc_rest.inc -- the [dev] rows of the resting creature's drill and its red arm.
// Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry
// forms are config_registry_rows.inc's.

CFG_FLAG(npc_rest_drill, "npc_rest_drill", "dev", false, "VOTVCOOP_NPC_REST_DRILL",
    "Drill, creatures standing still on the pose stream; set on the host and ONE client, and VOTVCOOP_CAN_DIR on both. The "
    "host births twenty kerfurs and stops them, counts the poses due for the first and the stream's bytes, then moves the "
    "first once: few may go while it stands, and the client's copy must follow the step. Ends on 'rig: VERDICT npc-rest'. "
    "Red arm: npc_pose_rest_off on the host. It MUTATES the world.")
CFG_FLAG(npc_pose_rest_off, "npc_pose_rest_off", "dev", false, "VOTVCOOP_NPC_POSE_REST_OFF",
    "Red arm of npc_rest_drill, on the host: every tracked creature's pose goes every tick, standing still or not.")
