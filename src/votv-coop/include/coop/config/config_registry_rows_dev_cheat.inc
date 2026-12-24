// coop/config/config_registry_rows_dev_cheat.inc -- the [dev] row of the cheat tools drill. Included by
// config_registry_rows_dev.inc where the row stood, so it keeps its place in every expansion of the list. The entry
// forms are config_registry_rows.inc's.

CFG_ENUM(cheat_drill, "cheat_drill", "dev", "off", "off|on|creature", "VOTVCOOP_CHEAT_DRILL",
    "Drill (BOTH peers): the host's and the players' cheat tools. The host spawns two crowbars, adds points and fires an "
    "event through the panels' calls and the client must see each; with net.allow_player_cheats at its default the client's "
    "three requests are all refused and move nothing; with it yes the client's points, crowbars and event run on the host and "
    "mirror here, a story event and an unlisted prop are refused; then the hostile arms (raw requests no panel makes, each "
    "refused with its reason; a ten-prop request drains the request bucket and the next is answered Rate; eight removals "
    "against 50000 leave 0; two requests in flight; a withheld right answered Off; Unstuck onto the NavMesh); reset, the "
    "next request is refused again. Each peer first presses the Tools window's tabs it is offered (drill_cursor on). Lines tagged [CHEAT-DRILL]; the "
    "host's PASS, FAIL or INVALID line is the verdict, and a FAIL is said to the peer at once. `creature` runs the creature arm "
    "alone: a guest with the right presses the mod's spawn menu and the spawn tool with a zombie and the menu with a crowbar, "
    "each made by the host where the guest's game chose; fills the limit of guest creatures; sends raw requests; and presses "
    "once more with the right taken.")
CFG_FLAG(cheat_node_check_off, "cheat_node_check_off", "dev", false, "VOTVCOOP_CHEAT_NODE_CHECK_OFF",
    "Developer red arm: never set (HOST). 1 makes the host skip the player's own entry multivoid.dev.local.cheats when it "
    "judges a cheat request, so a request from a player whose right the host withheld runs, and the cheat drill's "
    "withheld arm must FAIL.")
CFG_FLAG(cheat_open_check_off, "cheat_open_check_off", "dev", false, "VOTVCOOP_CHEAT_OPEN_CHECK_OFF",
    "Developer red arm: never set (HOST). 1 makes the host skip the rule for what a player may fire or spawn, so a "
    "request for an event that is not Safe, or for an explosive prop, runs, and the cheat drill's refusal arm must "
    "FAIL.")
CFG_ENUM(cheat_creature_ask_off, "cheat_creature_ask_off", "dev", "off", "off|menu|gun", "VOTVCOOP_CHEAT_CREATURE_ASK_OFF",
    "Developer red arm: never set (CLIENT). `menu` asks the host for a click of the spawn menu in front of the player instead "
    "of at the point, and leaves the game's own menu alone; `gun` does not ask for the spawn tool's refused press. The cheat "
    "drill's creature arm must FAIL at that press.")
CFG_FLAG(cheat_creature_limit_off, "cheat_creature_limit_off", "dev", false, "VOTVCOOP_CHEAT_CREATURE_LIMIT_OFF",
    "Developer red arm: never set (HOST). 1 makes the host count no creature against the limit of those guests asked for, "
    "so the seventeenth is made and the cheat drill's creature arm must FAIL.")
CFG_FLAG(cheat_point_check_off, "cheat_point_check_off", "dev", false, "VOTVCOOP_CHEAT_POINT_CHECK_OFF",
    "Developer red arm: never set (HOST). 1 makes the host take a guest's point as it comes, however far and whatever the "
    "count, so the cheat drill's creature arm must FAIL at its first raw request.")
CFG_FLAG(cheat_count_cost_off, "cheat_count_cost_off", "dev", false, "VOTVCOOP_CHEAT_COUNT_COST_OFF",
    "Developer red arm: never set (BOTH peers). 1 makes a request for props cost one token whatever its count, on the "
    "host's judge and on the client's mirror, so two requests for ten props in a row both run, and the cheat drill's "
    "budget arm must FAIL.")
CFG_FLAG(cheat_notice_always, "cheat_notice_always", "dev", false, "VOTVCOOP_CHEAT_NOTICE_ALWAYS",
    "Developer red arm: never set (HOST). 1 makes the host send the line of a guest's cheats whatever chat.player_cheats "
    "says, and to the guest who cheated as well.")
CFG_FLAG(event_bind_conflict_check_off, "event_bind_conflict_check_off", "dev", false,
    "VOTVCOOP_EVENT_BIND_CONFLICT_CHECK_OFF",
    "Developer red arm: never set (BOTH peers). 1 makes a key bound to an event skip the question of whether the game "
    "binds that key itself, so E (the game's use key) is bound instead of refused, and the cheat drill's keybind arm "
    "must FAIL.")
CFG_FLAG(event_bind_direct_fire, "event_bind_direct_fire", "dev", false, "VOTVCOOP_EVENT_BIND_DIRECT_FIRE",
    "Developer red arm: never set (BOTH peers). 1 makes the press of a key bound to an event fire it on the thread "
    "that recorded the press instead of posting it to the game thread, and the cheat drill's keybind arm, which "
    "records the press from another thread, must FAIL.")
CFG_FLAG(event_bind_window_off, "event_bind_window_off", "dev", false, "VOTVCOOP_EVENT_BIND_WINDOW_OFF",
    "Developer red arm: never set (HOST). 1 makes the window filter let the key the cheat drill posts go by, so that "
    "press in the game's window fires nothing and the drill's keybind arm must FAIL on the host.")
CFG_FLAG(event_bind_modal_check_off, "event_bind_modal_check_off", "dev", false, "VOTVCOOP_EVENT_BIND_MODAL_CHECK_OFF",
    "Developer red arm: never set (HOST). 1 makes the window filter not ask whether a window or dialog of ours is up for "
    "the key the cheat drill posts, so that press fires the bound event behind it and the drill's keybind arm must FAIL on "
    "the host.")
CFG_FLAG(event_bind_open_check_off, "event_bind_open_check_off", "dev", false, "VOTVCOOP_EVENT_BIND_OPEN_CHECK_OFF",
    "Developer red arm: never set (BOTH peers). 1 makes a client's press of a key bound to an event skip the question of "
    "whether a player is offered that event, so a key bound to a story event is taken and its request sent to the host, "
    "and the cheat drill's keybind arm must FAIL.")
