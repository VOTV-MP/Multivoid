// coop/config/config_registry_rows_dev_roach.inc -- the [dev] rows of the roach drill (coop/dev/roach_drill): its arms and
// its reds. Included by config_registry_rows_dev_siblings.inc after the killer wisp rows, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(npc_rest_drill, "npc_rest_drill", "dev", false, "VOTVCOOP_NPC_REST_DRILL",
    "Drill, a creature standing still on the pose stream; set on the host and ONE client, and VOTVCOOP_CAN_DIR on both. The "
    "host births a kerfur and stops it, counts the poses sent for it, then moves it once: few may go while it stands, and the "
    "client's copy must follow the step. Ends on 'rig: VERDICT npc-rest'. Red arm: npc_pose_rest_off on the host. It MUTATES "
    "the world.")
CFG_FLAG(npc_pose_rest_off, "npc_pose_rest_off", "dev", false, "VOTVCOOP_NPC_POSE_REST_OFF",
    "Red arm of npc_rest_drill, on the host: every tracked creature's pose goes every tick, standing still or not.")
CFG_ENUM(roach_drill, "roach_drill", "dev", "off", "off|take|look|interval", "VOTVCOOP_ROACH_DRILL",
    "Drill, the roach lane's client-side effects; set on BOTH peers, and VOTVCOOP_CAN_DIR on both. take -- the client "
    "sets its own roach cap (the master's maxAmount) to 3, the host adds eight roaches around its player with the game's "
    "own addRoach: the client must settle at 3 roaches and rebuild its population no more through two further snapshots "
    "('rig: VERDICT roach-take PASS|FAIL|INVALID'). look -- the client sets its own food to 0, the host adds the roaches: "
    "a roll of the burger look must leave every roach of the client's with the burger mesh on the component itself ('rig: "
    "VERDICT roach-look'). interval -- the client is fed when the host's roaches arrive, then its food is set to 0: the "
    "look must turn every roach to the burger mesh by the summoner's own tick interval, read from its class through the "
    "parents ('rig: VERDICT roach-interval'). It MUTATES the world (roaches are added) and the client's food. Run it on a "
    "fresh host world.")
CFG_FLAG(roach_interval_off, "roach_interval_off", "dev", false, "VOTVCOOP_ROACH_INTERVAL_OFF",
    "Developer red arm of the roach drill (interval): never set; the client. The summoner's tick interval is not looked up, "
    "so its read fails as it did when the lookup asked the summoner's own class alone, no later roll of the look ever runs, "
    "and the drill must FAIL at the failed read.")
CFG_FLAG(roach_take_all_off, "roach_take_all_off", "dev", false, "VOTVCOOP_ROACH_TAKE_ALL_OFF",
    "Developer red arm of the roach drill (take): never set; the client. Every host roach is asked of the client's addRoach, "
    "as before the filter of the roaches it can add, so with a cap below the host's count it rebuilds at every snapshot and "
    "the drill must FAIL at its first rebuild past the cap.")
CFG_FLAG(roach_look_off, "roach_look_off", "dev", false, "VOTVCOOP_ROACH_LOOK_OFF",
    "Developer red arm of the roach drill (look): never set; the client. The burger look's roll is counted and sets no mesh, "
    "so a hungry client's roaches keep the roach mesh and the drill must FAIL at the first roll that passed over them.")
