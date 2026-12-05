// coop/config/config_registry_rows_dev_ragdoll.inc -- the [dev] rows of the fallen peer's body: the anatomical limits of each joint kind of
// the physics asset it simulates on (coop/player/peer_ragdoll_asset) and its follow's tuning (peer_ragdoll_follow). Included by
// config_registry_rows_dev_siblings.inc after its other rows, so each row keeps its place in every expansion of the list.
// The entry forms are config_registry_rows.inc's. The joint rows are read when a world prepares the asset, the follow rows when a
// fall starts; a change applies from the next one.

CFG_FLOAT(ragdoll_joint_hip_swing1_deg, "ragdoll_joint_hip_swing1_deg", "dev", 60.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_HIP_SWING1_DEG",
    "A fallen peer's body: the hip's (thigh-to-pelvis joint) swing1 limit in degrees.")
CFG_FLOAT(ragdoll_joint_hip_swing2_deg, "ragdoll_joint_hip_swing2_deg", "dev", 25.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_HIP_SWING2_DEG",
    "A fallen peer's body: the hip's swing2 limit in degrees.")
CFG_FLOAT(ragdoll_joint_hip_twist_deg, "ragdoll_joint_hip_twist_deg", "dev", 15.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_HIP_TWIST_DEG",
    "A fallen peer's body: the hip's twist limit in degrees.")
CFG_FLOAT(ragdoll_joint_knee_deg, "ragdoll_joint_knee_deg", "dev", 80.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_KNEE_DEG",
    "A fallen peer's body: the knee's hinge angle in degrees, on swing1; the other swing and the twist are locked.")
CFG_FLOAT(ragdoll_joint_foot_swing1_deg, "ragdoll_joint_foot_swing1_deg", "dev", 20.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_FOOT_SWING1_DEG",
    "A fallen peer's body: the foot's swing1 limit in degrees.")
CFG_FLOAT(ragdoll_joint_foot_swing2_deg, "ragdoll_joint_foot_swing2_deg", "dev", 20.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_FOOT_SWING2_DEG",
    "A fallen peer's body: the foot's swing2 limit in degrees.")
CFG_FLOAT(ragdoll_joint_foot_twist_deg, "ragdoll_joint_foot_twist_deg", "dev", 10.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_FOOT_TWIST_DEG",
    "A fallen peer's body: the foot's twist limit in degrees.")
CFG_FLOAT(ragdoll_joint_waist_swing1_deg, "ragdoll_joint_waist_swing1_deg", "dev", 30.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_WAIST_SWING1_DEG",
    "A fallen peer's body: the waist's (chest-to-pelvis joint) swing1 limit in degrees.")
CFG_FLOAT(ragdoll_joint_waist_swing2_deg, "ragdoll_joint_waist_swing2_deg", "dev", 30.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_WAIST_SWING2_DEG",
    "A fallen peer's body: the waist's swing2 limit in degrees.")
CFG_FLOAT(ragdoll_joint_waist_twist_deg, "ragdoll_joint_waist_twist_deg", "dev", 20.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_WAIST_TWIST_DEG",
    "A fallen peer's body: the waist's twist limit in degrees.")
CFG_FLOAT(ragdoll_joint_neck_swing1_deg, "ragdoll_joint_neck_swing1_deg", "dev", 30.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_NECK_SWING1_DEG",
    "A fallen peer's body: the neck's (head-to-chest joint) swing1 limit in degrees.")
CFG_FLOAT(ragdoll_joint_neck_swing2_deg, "ragdoll_joint_neck_swing2_deg", "dev", 30.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_NECK_SWING2_DEG",
    "A fallen peer's body: the neck's swing2 limit in degrees.")
CFG_FLOAT(ragdoll_joint_neck_twist_deg, "ragdoll_joint_neck_twist_deg", "dev", 30.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_NECK_TWIST_DEG",
    "A fallen peer's body: the neck's twist limit in degrees.")
CFG_FLOAT(ragdoll_joint_shoulder_swing1_deg, "ragdoll_joint_shoulder_swing1_deg", "dev", 70.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_SHOULDER_SWING1_DEG",
    "A fallen peer's body: the shoulder's (upper-arm-to-chest joint) swing1 limit in degrees.")
CFG_FLOAT(ragdoll_joint_shoulder_swing2_deg, "ragdoll_joint_shoulder_swing2_deg", "dev", 70.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_SHOULDER_SWING2_DEG",
    "A fallen peer's body: the shoulder's swing2 limit in degrees.")
CFG_FLOAT(ragdoll_joint_shoulder_twist_deg, "ragdoll_joint_shoulder_twist_deg", "dev", 30.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_SHOULDER_TWIST_DEG",
    "A fallen peer's body: the shoulder's twist limit in degrees.")
CFG_FLOAT(ragdoll_joint_elbow_deg, "ragdoll_joint_elbow_deg", "dev", 90.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_ELBOW_DEG",
    "A fallen peer's body: the elbow's hinge angle in degrees, on swing1; the other swing and the twist are locked.")
CFG_FLOAT(ragdoll_joint_hand_swing1_deg, "ragdoll_joint_hand_swing1_deg", "dev", 30.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_HAND_SWING1_DEG",
    "A fallen peer's body: the hand's swing1 limit in degrees.")
CFG_FLOAT(ragdoll_joint_hand_swing2_deg, "ragdoll_joint_hand_swing2_deg", "dev", 30.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_HAND_SWING2_DEG",
    "A fallen peer's body: the hand's swing2 limit in degrees.")
CFG_FLOAT(ragdoll_joint_hand_twist_deg, "ragdoll_joint_hand_twist_deg", "dev", 15.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_HAND_TWIST_DEG",
    "A fallen peer's body: the hand's twist limit in degrees.")
CFG_FLOAT(ragdoll_joint_toe_swing1_deg, "ragdoll_joint_toe_swing1_deg", "dev", 10.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_TOE_SWING1_DEG",
    "A fallen peer's body: the toe's (the wheels bone's) swing1 limit in degrees.")
CFG_FLOAT(ragdoll_joint_toe_swing2_deg, "ragdoll_joint_toe_swing2_deg", "dev", 10.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_TOE_SWING2_DEG",
    "A fallen peer's body: the toe's swing2 limit in degrees.")
CFG_FLOAT(ragdoll_joint_toe_twist_deg, "ragdoll_joint_toe_twist_deg", "dev", 10.0f, 0, 180, "VOTVCOOP_RAGDOLL_JOINT_TOE_TWIST_DEG",
    "A fallen peer's body: the toe's twist limit in degrees.")
CFG_INT(ragdoll_follow_tau_ms, "ragdoll_follow_tau_ms", "dev", 250, 10, 5000, "VOTVCOOP_RAGDOLL_FOLLOW_TAU_MS",
    "A fallen peer's body: the time constant in milliseconds of the pelvis pull toward the sender's streamed pelvis (XY). "
    "Read at each fall's start.")
CFG_INT(ragdoll_follow_max_cms, "ragdoll_follow_max_cms", "dev", 300, 0, 5000, "VOTVCOOP_RAGDOLL_FOLLOW_MAX_CMS",
    "A fallen peer's body: the largest speed in cm/s the pelvis pull adds to the streamed velocity.")
CFG_INT(ragdoll_follow_dead_cm, "ragdoll_follow_dead_cm", "dev", 20, 0, 1000, "VOTVCOOP_RAGDOLL_FOLLOW_DEAD_CM",
    "A fallen peer's body: within this many cm of the streamed pelvis (XY), and nearly still, the body gets no write.")
CFG_INT(ragdoll_follow_dead_cms, "ragdoll_follow_dead_cms", "dev", 5, 0, 1000, "VOTVCOOP_RAGDOLL_FOLLOW_DEAD_CMS",
    "A fallen peer's body: the streamed speed in cm/s under which the dead band applies while the sender still moves.")
CFG_INT(ragdoll_follow_wake_cm, "ragdoll_follow_wake_cm", "dev", 40, 0, 1000, "VOTVCOOP_RAGDOLL_FOLLOW_WAKE_CM",
    "A fallen peer's body: while the sender's pelvis rests, the body is written only once it is this many cm away (XY); "
    "the writes run until it is back inside the dead band.")
CFG_INT(ragdoll_follow_rest_cms, "ragdoll_follow_rest_cms", "dev", 5, 0, 1000, "VOTVCOOP_RAGDOLL_FOLLOW_REST_CMS",
    "A fallen peer's body: the sender's pelvis is at rest when its streamed speed in cm/s stays under this ...")
CFG_INT(ragdoll_follow_rest_ms, "ragdoll_follow_rest_ms", "dev", 500, 0, 60000, "VOTVCOOP_RAGDOLL_FOLLOW_REST_MS",
    "A fallen peer's body: ... for this many milliseconds.")
CFG_INT(ragdoll_follow_warp_cm, "ragdoll_follow_warp_cm", "dev", 300, 0, 100000, "VOTVCOOP_RAGDOLL_FOLLOW_WARP_CM",
    "A fallen peer's body: farther than this many cm from the streamed pelvis (XY), the body is placed over it at once "
    "instead of pulled. 0 never places. Read at each fall's start.")
