// coop/config/config_registry_rows_dev_modules.inc -- the [dev] rows of the module drill (coop/dev/physmods_drill), of the
// desk blast drill (coop/dev/desk_blast_drill) and of the red arms in the code they judge. Included by
// config_registry_rows_dev.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(physmods_drill, "physmods_drill", "dev", false, "VOTVCOOP_PHYSMODS_DRILL",
    "Drill of the desk's physical modules; set on the host and BOTH clients (the rig's --clients 2), with a client that "
    "leaves and rejoins (--rejoin). The host takes a module out of a desk slot before anybody joins; then the clients use, "
    "carry, drop, throw and take modules on the desk, the host does the same, a client uses one on the radar panel, and a "
    "slot is changed while a client is away. "
    "After each step the host counts every module: its slots, its world, its own hand and bag, and each client's. The host "
    "says the one verdict, rig: VERDICT modules. MUTATES the world: keeps the desk cold. Reds: module_end_off, "
    "module_make_off, module_birth_touch (host), module_ask_off, module_guard_off (clients).")
CFG_FLAG(module_end_off, "module_end_off", "dev", false, "VOTVCOOP_MODULE_END_OFF",
    "Developer red arm of the module drill (the host): never set. A client's plug fills the slot and leaves the module's "
    "prop in the world, so the drill counts one module too many and must FAIL.")
CFG_FLAG(module_make_off, "module_make_off", "dev", false, "VOTVCOOP_MODULE_MAKE_OFF",
    "Developer red arm of the module drill (the host): never set. A client's unplug empties the slot and makes no module, "
    "so the drill counts one too few and must FAIL.")
CFG_FLAG(module_birth_touch, "module_birth_touch", "dev", false, "VOTVCOOP_MODULE_BIRTH_TOUCH",
    "Developer red arm of the module drill (the host): never set. A module the host makes for a client can be plugged while "
    "it is being born, before it has an id, so the client's own module is ended with no ask and the drill must FAIL.")
CFG_FLAG(module_ask_off, "module_ask_off", "dev", false, "VOTVCOOP_MODULE_ASK_OFF",
    "Developer red arm of the module drill (the clients): never set. A module let go at a slot is not asked for when it "
    "gets its id, and one thrown or kicked into it is not either, so the slot stays empty and the drill must FAIL.")
CFG_FLAG(module_guard_off, "module_guard_off", "dev", false, "VOTVCOOP_MODULE_GUARD_OFF",
    "Developer red arm of the module drill (the clients): never set. A slot just emptied is not held for the player who "
    "takes its module, so a grip that touches it asks to plug it back and the drill must FAIL. A run whose grip never "
    "touched it says so and proves nothing.")
CFG_FLAG(desk_blast_drill, "desk_blast_drill", "dev", false, "VOTVCOOP_DESK_BLAST_DRILL",
    "Drill of the blasts of a desk that is on; set on the host and BOTH clients (the rig's --host-fresh --clients 2), with "
    "the save's cold swap rule left on. One client presses, uses, drops and throws modules at desk slots and lets one go "
    "that the host then puts before a slot; the host takes it up and puts it there. The host counts every blast and module and "
    "says the one verdict, rig: VERDICT desk-blast. MUTATES the world. Reds: desk_blast_off (clients), desk_touch_off "
    "and module_hand_keep (host).")
CFG_FLAG(desk_blast_off, "desk_blast_off", "dev", false, "VOTVCOOP_DESK_BLAST_OFF",
    "Developer red arm of the desk blast drill (the clients): never set. The blast a desk that is on makes at this player "
    "is not asked of the host, so a module this player brings to it blasts nobody.")
CFG_FLAG(desk_touch_off, "desk_touch_off", "dev", false, "VOTVCOOP_DESK_TOUCH_OFF",
    "Developer red arm of the desk blast drill (the host): never set. The host's own touch of a guest's module at a desk "
    "that is on is not left undone, so the host's player is blasted as well.")
CFG_FLAG(module_hand_keep, "module_hand_keep", "dev", false, "VOTVCOOP_MODULE_HAND_KEEP",
    "Developer red arm of the desk blast drill (the host): never set. A module the host takes up still counts as a guest's, "
    "so the host's own put to a desk that is on blasts nobody.")
