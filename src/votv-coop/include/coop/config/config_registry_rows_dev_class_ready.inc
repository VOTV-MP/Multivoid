// coop/config/config_registry_rows_dev_class_ready.inc -- the [dev] rows of the class-ready drill (coop/dev/class_ready_drill.h) and
// its red arms. Included by config_registry_rows_dev_siblings.inc at its end, as _dev_class_load.inc is, so each row keeps its
// place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(class_ready_drill, "class_ready_drill", "dev", "off", "off|load|travel|unload", "VOTVCOOP_CLASS_READY_DRILL",
    "Drill, host only: at its world-ready the host watches, through class_ready, a Blueprint class of the game's prop catalog that "
    "this process has not loaded, then loads it through the engine (the class resolver, on demand). 'load' says 'rig: VERDICT "
    "classready PASS|FAIL|INVALID': PASS when the ready call came after the load with the loaded class, decided on the call; FAIL "
    "when the load returned a loaded class and the call never came by the next drain; INVALID when the world never readies, the "
    "registry holds no unloaded prop class, or no candidate loads. Loads one class. 'travel' is a measure, host only: "
    "at the host's world-ready it records what every class_ready group holds, travels to the menu and loads the "
    "save again, then logs per group whether a class of it was unlisted, made ready again or left stale, and says 'rig: VERDICT "
    "classready-travel PASS|FAIL stale=<n> unlisted=<n> recalled=<n> dead=<n>' (FAIL when a group is stale or a kept function is dead, INVALID when "
    "the trip does not complete or no class went). 'unload' loads one "
    "such class, watches it as a group and asks the engine's purge until the index unlists it, then says 'rig: VERDICT "
    "classready-unload PASS|FAIL|INVALID': PASS when the group's gone ran once for that unlisting, FAIL when the class was "
    "unlisted and gone never ran, INVALID when the engine never unloads the class or it does not load.")
CFG_FLAG(class_ready_announce_off, "class_ready_announce_off", "dev", false, "VOTVCOOP_CLASS_READY_ANNOUNCE_OFF",
    "Developer red arm of class_ready_drill=load: never set. The object index announces no class loaded, so the class the drill "
    "loads is returned loaded and nobody is told, and the drill says 'rig: VERDICT classready FAIL'.")
CFG_FLAG(class_ready_gone_off, "class_ready_gone_off", "dev", false, "VOTVCOOP_CLASS_READY_GONE_OFF",
    "Developer red arm of class_ready_drill=unload: never set. class_ready calls no gone function, so the class the engine "
    "unloads is unlisted and its group is never told, and the drill says 'rig: VERDICT classready-unload FAIL'.")
CFG_ENUM(class_trip_red, "class_trip_red", "dev", "off", "off|pointer|group", "VOTVCOOP_CLASS_TRIP_RED",
    "Developer red arms of class_ready_drill=travel, host only. 'pointer' notes a function of a class every new world loads anew "
    "(the cargo lift's) as if a wrapper kept it; 'group' watches that class with a group of the drill's own that "
    "hears no class go. Each must end in "
    "'rig: VERDICT classready-travel FAIL', the first with dead=1 and the function's name, the second with stale above 0.")
