// coop/config/config_registry_rows_dev_ragdoll_drill.inc -- the [dev] rows of the fallen peer's drill (coop/dev/ragdoll_body_drill): its
// arm and the eleven red knobs, each one `if` in the product at the site it withholds. Included by config_registry_rows_dev_siblings.inc
// after config_registry_rows_dev_ragdoll.inc. The entry forms are config_registry_rows.inc's. Nothing here ships enabled.

CFG_ENUM(ragdoll_drill, "ragdoll_drill", "dev", "off", "off|body|plush|follow|join|join2|skin|longflop|hostile|cost|push", "VOTVCOOP_RAGDOLL_DRILL",
    "Drill (BOTH peers): how a viewer shows a fallen peer. The host says rig: VERDICT ragdoll-drill PASS; any peer says FAIL or "
    "INVALID where it is decided, and nothing runs after a FAIL. body: six rises, the peers alternating, each judged at the rise, the "
    "end and the recover. plush: two rises under world.ragdoll_plush. follow: a body fall whose sender's plush is moved 3 m after the "
    "rise. join: the host lies down (its auto get-up off) before the client joins; the joiner judges the rise and its place, then the "
    "end. join2: the first client lies down and a second joins (run with --clients 2). skin: the sender wears a builtin and then a "
    "pak skin, and changes skin during a third fall (a guard that the engine keeps the bodies simulating); the builtin one's dress is judged on "
    "both peers' screens. longflop: a 60 s fall with the auto get-up off, reported and never judged. hostile: forged ragdoll poses, the client "
    "sending and the host judging the caps. cost (the HOST only; the client idles): 14 spare puppets fall and rest in a row in front "
    "of the host, and the host's frame time (the gap between presents, uncapped) is judged against the build sheet's bound: falling "
    "+2 ms, resting +0.5 ms over a body-free baseline. push (the host falls, the client judges; the host pins world.ragdoll_plush "
    "for each round this session only): the client stands 40 cm from the sender by the game's teleport and records its own "
    "player's move and peak speed from the rise to the settled event; round 1 the body display must have moved it 10 cm "
    "(its peak speed is reported), round 2 the plush is the reference, measured and not judged.")
CFG_FLAG(ragdoll_drill_no_simulate, "ragdoll_drill_no_simulate", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_NO_SIMULATE",
    "Developer red of the ragdoll drill (the viewer): never set. A body rise skips the simulate call and the awake refusal, so the "
    "Mesh is shown frozen (arm body fails its mechanism at the end).")
CFG_FLAG(ragdoll_drill_no_pull, "ragdoll_drill_no_pull", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_NO_PULL",
    "Developer red of the ragdoll drill (the viewer): never set. The body follow skips its velocity write (arm follow, with "
    "ragdoll_follow_warp_cm 0, fails its end place).")
CFG_FLAG(ragdoll_drill_style_ignored, "ragdoll_drill_style_ignored", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_STYLE_IGNORED",
    "Developer red of the ragdoll drill (the viewer): never set. The style captured at a rise is always body (arm plush fails at the "
    "rise).")
CFG_FLAG(ragdoll_drill_no_restore, "ragdoll_drill_no_restore", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_NO_RESTORE",
    "Developer red of the ragdoll drill (the viewer): never set. A body's end skips the re-attach (the recover check fails).")
CFG_FLAG(ragdoll_drill_no_place, "ragdoll_drill_no_place", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_NO_PLACE",
    "Developer red of the ragdoll drill (the viewer): never set. The 3D placement of the Mesh, at the rise and at a warp, is "
    "skipped (arm join fails its place).")
CFG_FLAG(ragdoll_drill_no_rest, "ragdoll_drill_no_rest", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_NO_REST",
    "Developer red of the ragdoll drill (the viewer): never set. The body follow's rest hysteresis is bypassed: it never sleeps while "
    "the sender lies at rest and pulls at every packet, the defect the hysteresis fixed (arm body fails its rest: \"never rests\"). "
    "Read at the first body packet of the session.")
CFG_FLAG(ragdoll_drill_feet_live, "ragdoll_drill_feet_live", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_FEET_LIVE",
    "Developer red of the ragdoll drill (the viewer): never set. A live rise (the puppet was seen standing) takes the late join's feet "
    "placement, which starts the body about a metre above the sender's plush (arm body fails its rise height).")
CFG_FLAG(ragdoll_drill_no_clamp, "ragdoll_drill_no_clamp", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_NO_CLAMP",
    "Developer red of the ragdoll drill (the receiver): never set. The receive caps of a ragdoll pose's velocities are not applied, so "
    "an over-cap pose is stored as it came (arm hostile fails its linear cap). Read at a session's start.")
CFG_FLAG(ragdoll_drill_cap_low, "ragdoll_drill_cap_low", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_CAP_LOW",
    "Developer red of the ragdoll drill (the receiver): never set. The angular receive cap reads 10 deg/s, so an honest fall is "
    "scaled down (an honest arm, body for one, fails its honest check). Read at a session's start.")
CFG_FLAG(ragdoll_drill_capsule_aside, "ragdoll_drill_capsule_aside", "dev", false, "VOTVCOOP_RAGDOLL_DRILL_CAPSULE_ASIDE",
    "Developer red of the ragdoll drill (the viewer): never set. A body rise sets the fallen puppet's capsule to no collision for the "
    "fall, so nothing pushes a player standing in the body's way (arm push fails its body round: the player moved under 10 cm, "
    "\"did not push\").")
CFG_ENUM(skin_outfit_red, "skin_outfit_red", "dev", "off", "off|none|stay|sight", "VOTVCOOP_SKIN_OUTFIT_RED",
    "Developer red of the ragdoll drill's skin arm (both peers): never set. none: the maid's dress is never put on (the arm fails: "
    "wears no dress). stay: the dress does not follow the body's meshes, so it hangs in the air over a fallen player (the arm fails: "
    "the dress is drawn while a mesh is hidden). sight: both dresses are drawn for everyone, so a player sees the one of the whole body "
    "before their own eyes (the arm fails: not drawn for the same players).")
