// coop/config/config_registry_rows_dev_quit.inc -- the [dev] rows of a run the game ends by closing itself
// (coop/player/run_end_quit): its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(quit_drill, "quit_drill", "dev", "off", "off|endings|check", "VOTVCOOP_QUIT_DRILL",
    "Drill, the game closing itself to end a run; set on the host and ONE client in a story game, and VOTVCOOP_CAN_DIR on "
    "both. endings: the host alone gets the game's own end; the mod's spawner makes no super physgun; two creatures catch "
    "the client and the locker looker the host, and a super physgun made past the spawner is removed, each end refused "
    "once; the pause menu's Exit still closes the client's game. check: a creature born without its spawner's mark still "
    "closes the client's game. The run ends on `rig: VERDICT quit PASS|FAIL|INVALID`.")
CFG_ENUM(quit_red, "quit_red", "dev", "off", "off|let|repeat|all|gun|spawner", "VOTVCOOP_QUIT_RED",
    "Developer red arm of quit_drill, on the client (spawner: on the host): never set. let: no ending is refused. repeat: "
    "the creature that ended the run is left standing. all: the game's own check is refused as an ending is. gun: a super "
    "physgun outside Sandbox closes the game, as the game wrote it. spawner: the mod's spawner makes the gun outside "
    "Sandbox. Each must make the drill say FAIL.")
