// coop/config/config_registry_rows_dev_roach.inc -- the [dev] rows of the roach drill (coop/dev/roach_drill): its arms and
// its reds. Included by config_registry_rows_dev_siblings.inc after the killer wisp rows, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(roach_drill, "roach_drill", "dev", "off", "off|take|look|interval|glide|stomp", "VOTVCOOP_ROACH_DRILL",
    "Drill, the roach lane's client-side effects; set on BOTH peers, and VOTVCOOP_CAN_DIR on both. take -- the client "
    "sets its own roach cap (the master's maxAmount) to 3, the host adds eight roaches around its player with the game's "
    "own addRoach: the client must settle at 3 roaches and rebuild its population no more through two further snapshots "
    "('rig: VERDICT roach-take PASS|FAIL|INVALID'). look -- the client sets its own food to 0, the host adds the roaches: "
    "a roll of the burger look must leave every roach of the client's with the burger mesh on the component itself ('rig: "
    "VERDICT roach-look'). interval -- the client is fed when the host's roaches arrive, then its food is set to 0: the "
    "look must turn every roach to the burger mesh by the summoner's own tick interval, read from its class through the "
    "parents ('rig: VERDICT roach-interval'). glide -- the host adds the roaches and they walk: over 40 host snapshots, under a tenth "
    "of the client's roach motion may come in single-frame steps over 10 cm, no copy may be turned past the host's own turns "
    "and no rebuild may happen ('rig: VERDICT roach-glide'). stomp -- the client steps on one of its roaches by the game's "
    "own footstep call: one ask must leave, the host's count must fall by one and its game leave one husk that ends by itself, "
    "with no rebuild on the client and that husk alone there ('rig: VERDICT "
    "roach-stomp'). It MUTATES the world (roaches are added) and the client's food. Run it on a "
    "fresh host world.")
CFG_INT(roach_drill_count, "roach_drill_count", "dev", 8, 1, 128, "VOTVCOOP_ROACH_DRILL_COUNT",
    "The roaches the host adds on the roach drill's glide arm; set on BOTH peers. Over 8, both peers' roach caps are raised "
    "to it so every one is taken; 128 is a full infestation, and the host logs the lane's pages, bytes and failed sends.")
CFG_FLAG(roach_ask_off, "roach_ask_off", "dev", false, "VOTVCOOP_ROACH_ASK_OFF",
    "Developer red arm of the roach drill (stomp): never set; the client. A roach the client's game removes is asked of the "
    "host no more, so the host keeps it and the drill must FAIL at the stomp, no RoachConsumed sent.")
CFG_FLAG(roach_husk_off, "roach_husk_off", "dev", false, "VOTVCOOP_ROACH_HUSK_OFF",
    "Developer red arm of the roach drill (stomp): never set; the client. A roach crushed on the client leaves the husk its "
    "own game makes, which no other peer has, and the ask names none, so the drill must FAIL on the host, which holds no husk.")
CFG_FLAG(roach_interval_off, "roach_interval_off", "dev", false, "VOTVCOOP_ROACH_INTERVAL_OFF",
    "Developer red arm of the roach drill (interval): never set; the client. The summoner's tick interval is not looked up, "
    "so its read fails as it did when the lookup asked the summoner's own class alone, no later roll of the look ever runs, "
    "and the drill must FAIL at the failed read.")
CFG_FLAG(roach_take_all_off, "roach_take_all_off", "dev", false, "VOTVCOOP_ROACH_TAKE_ALL_OFF",
    "Developer red arm of the roach drill (take): never set; the client. Every host roach is asked of the client's addRoach, "
    "as before the filter of the roaches it can add, so with a cap below the host's count it rebuilds at every snapshot and "
    "the drill must FAIL at its first rebuild past the cap.")
CFG_FLAG(roach_glide_off, "roach_glide_off", "dev", false, "VOTVCOOP_ROACH_GLIDE_OFF",
    "Developer red arm of the roach drill (glide): never set; the client. Each host snapshot sets the client's roaches at "
    "their poses at once, with no glide between snapshots, so a walking roach jumps at every snapshot and the drill must "
    "FAIL on the share of its motion made in big single-frame steps.")
CFG_FLAG(roach_look_off, "roach_look_off", "dev", false, "VOTVCOOP_ROACH_LOOK_OFF",
    "Developer red arm of the roach drill (look): never set; the client. The burger look's roll is counted and sets no mesh, "
    "so a hungry client's roaches keep the roach mesh and the drill must FAIL at the first roll that passed over them.")
