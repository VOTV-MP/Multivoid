// coop/config/config_registry_rows_dev_births.inc -- the [dev] rows of the creature births' drill, included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_STRING(births_drill, "births_drill", "dev", "", "VOTVCOOP_BIRTHS_DRILL", false,
    "Autonomous drill (BOTH peers, VOTVCOOP_CAN_DIR on both; MUTATES the world: the clock, the moon, creatures and "
    "props stood): who bears a creature or a listed world actor in a two-player game. off (or empty) is no drill; on is "
    "every step in order; or a list of steps parted by commas or + (kept, loading, krampus, slithers, follower, egg, "
    "treehouse, hound, toolgun, fireball, toolactor, ownfire, tv, thief, rejoin); alone is the host with no "
    "guest. Read by coop/dev/births_drill.h. The host says `rig: VERDICT births PASS|FAIL|INVALID`; kept needs the "
    "rig's --client-after at `births: the kept creatures stand`, rejoin its --rejoin at `births: the guest is ready to rejoin`.")
CFG_ENUM(births_red, "births_red", "dev", "off",
    "off|guest|host|load|table|brings|tv",
    "VOTVCOOP_BIRTHS_RED",
    "Developer red arm of births_drill: never set, and ignored outside a process the test rig started. guest: a "
    "guest's game bears every creature of its own. host: a creature born while a drill step's body runs is not "
    "enrolled. load: the save load is not told apart, so a guest's own save load is refused its creatures. table: of the "
    "births that are one player's own only the creatures' are told apart, so a guest's own fire is refused. brings: a "
    "guest's save load bears the classes the host's snapshot brings (the Eries), so a joiner bears its own beside the "
    "host's (read by erie_drill join-own-save). tv: a guest runs a TV spawner's begin play, so the step tv must FAIL.")
CFG_ENUM(slapper_red, "slapper_red", "dev", "off",
    "off|gate|target|anyone|deed|leave|back",
    "VOTVCOOP_SLAPPER_RED",
    "Developer red arm of births_drill's step thief: never set, and ignored outside a process the test rig started (HOST). "
    "gate: the summoner's tick is served no guest. target: a guest's slapper is not served that guest. anyone: a slapper "
    "that hunts one player runs the follower's pass. deed: an act of a player records nobody. leave: a leaver's slapper "
    "stays as it was. back: the thing the game puts back is not streamed to the guests.")
