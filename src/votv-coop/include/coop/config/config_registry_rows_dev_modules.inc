// coop/config/config_registry_rows_dev_modules.inc -- the [dev] rows of the module drill (coop/dev/physmods_drill) and of
// the red arms in the code it judges. Included by config_registry_rows_dev.inc. The entry forms are
// config_registry_rows.inc's.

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
