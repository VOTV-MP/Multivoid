// coop/config/config_registry_rows_dev_slot_reuse.inc -- the [dev] row of the slot reuse drill (coop/dev/slot_reuse_drill.h). The
// entry forms are config_registry_rows.inc's.

CFG_FLAG(slot_reuse_drill, "slot_reuse_drill", "dev", false, "VOTVCOOP_SLOT_REUSE_DRILL",
    "Drill, host only, alone in a world: makes objects nobody holds, lets the engine's purge take them and makes new ones until "
    "one stands at a kept address in the kept slot; there a pointer kept with its index says live and the mod's reference and "
    "element must say dead. Says 'rig: VERDICT slot-reuse PASS|FAIL|INVALID'; INVALID when no such object came within the bound.")
