// coop/config/config_registry_rows_dev_class_ready.inc -- the [dev] rows of the class-ready drill (coop/dev/class_ready_drill.h) and
// its red arm. Included by config_registry_rows_dev_siblings.inc at its end, as _dev_class_load.inc is, so each row keeps its
// place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(class_ready_drill, "class_ready_drill", "dev", "off", "off|load|travel", "VOTVCOOP_CLASS_READY_DRILL",
    "Drill, host only: at its world-ready the host asks class_ready for a Blueprint class of the game's prop catalog that this "
    "process has not loaded, then loads it through the engine (the class resolver, on demand). Says 'rig: VERDICT classready "
    "PASS|FAIL|INVALID': PASS when the callback came after the load with the loaded class, decided on the callback; FAIL when "
    "the load returned a loaded class and the callback never came by the next drain; INVALID when the world never readies, the "
    "registry holds no unloaded prop class, or no candidate loads. Loads one class. 'travel' is a measure, host only, with no "
    "pass or fail: at the host's world-ready it records what every class_ready entry holds, travels to the menu and loads the "
    "save again, then logs per entry whether its class was unlisted, called again or left stale, and says 'rig: VERDICT "
    "classready-travel DONE stale=<n> unlisted=<n>' (INVALID when the trip does not complete).")
CFG_FLAG(class_ready_announce_off, "class_ready_announce_off", "dev", false, "VOTVCOOP_CLASS_READY_ANNOUNCE_OFF",
    "Developer red arm of class_ready_drill: never set. The object index announces no class loaded, so the class the drill "
    "loads is returned loaded and nobody is told, and the drill says 'rig: VERDICT classready FAIL'.")
