// coop/config/config_registry_rows_dev_farm.inc -- the [dev] rows of the farm drills (a ripe crop's harvest, the mushrooms): their
// red arms. Included by config_registry_rows.inc after the dev rows, as _dev_item_spawn.inc is. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(farm_harvest_ask_off, "farm_harvest_ask_off", "dev", false, "VOTVCOOP_FARM_HARVEST_ASK_OFF",
    "Developer red arm of the farm harvest drill (VOTVCOOP_RUN_FARM_HARVEST, with VOTVCOOP_CAN_DIR on both peers): never "
    "set; set on the CLIENT. The watch on a plant's actionOptionIndex is left out, so the game's harvest of a ripe crop "
    "runs on the client and its yield stays on the client's screen: the host sees none of it, and the drill's first crop "
    "row says 'rig: VERDICT farm-harvest FAIL'.")
CFG_ENUM(mushroom_red, "mushroom_red", "dev", "off", "off|no_spawner_row|no_spore_row", "VOTVCOOP_MUSHROOM_RED",
    "Developer red arm of the mushroom drill (VOTVCOOP_RUN_MUSHROOM, with VOTVCOOP_CAN_DIR on both peers): never set; set "
    "on the CLIENT. no_spawner_row: a client's gate leaves the mushroom spawner's spawn row out, so the client's own "
    "spawner makes a mushroom and the drill's third leg says 'rig: VERDICT mushroom FAIL'. no_spore_row: it leaves the "
    "spore's hit row out, so the client's spore hit plants a mushroom plant and the sixth leg says FAIL.")
CFG_FLAG(plant_harvest_refusal_off, "plant_harvest_refusal_off", "dev", false, "VOTVCOOP_PLANT_HARVEST_REFUSAL_OFF",
    "Developer red arm of the plant-state drill's crafted harvest (VOTVCOOP_RUN_PLANT_STATE, with VOTVCOOP_CAN_DIR on both "
    "peers): never set; set on the HOST. A client's harvest edit for a plant the host does not hold is not refused, so it "
    "reads as a planting and plants the client's description; the drill's host judge says FAIL (f1=0).")
CFG_FLAG(plant_harvest_sound_off, "plant_harvest_sound_off", "dev", false, "VOTVCOOP_PLANT_HARVEST_SOUND_OFF",
    "Developer red arm of the farm harvest drill's sound checks (VOTVCOOP_RUN_FARM_HARVEST, with VOTVCOOP_CAN_DIR on both "
    "peers): never set; set on the CLIENT (or the HOST for its bush check). The plant's own harvestSound is not played "
    "for a harvest another player made, so the drill's first crop row says 'rig: VERDICT farm-harvest FAIL' at the "
    "sound count.")
