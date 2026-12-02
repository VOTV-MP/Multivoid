// coop/config/config_registry_rows_dev_farm.inc -- the [dev] rows of the farm drills (a ripe crop's harvest, the mushrooms): their
// red arms. Included by config_registry_rows.inc after the dev rows, as _dev_item_spawn.inc is. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(farm_harvest_ask_off, "farm_harvest_ask_off", "dev", false, "VOTVCOOP_FARM_HARVEST_ASK_OFF",
    "Developer red arm of the farm harvest drill (VOTVCOOP_RUN_FARM_HARVEST, with VOTVCOOP_CAN_DIR on both peers): never "
    "set; set on the CLIENT. The watch on a plant's actionOptionIndex is left out, so the game's harvest of a ripe crop "
    "runs on the client and its yield stays on the client's screen: the host sees none of it, and the drill's first crop "
    "row says 'rig: VERDICT farm-harvest FAIL'.")
