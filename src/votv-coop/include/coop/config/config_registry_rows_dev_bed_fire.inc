// coop/config/config_registry_rows_dev_bed_fire.inc -- the [dev] rows of the bed fire lane: its drill and its red arms.
// Included by config_registry_rows_dev.inc after the sleep lane's rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(bed_fire_drill, "bed_fire_drill", "dev", "off", "off|ask|forged", "VOTVCOOP_BED_FIRE_DRILL",
    "Drill (every peer), a client's cigarette fire in the bed (coop/dev/bed_fire_drill.h). ask: slot 1 lights a cigarette "
    "by its nearest bed until its roll makes the fire, which must be asked of the host, started there and held by slot 1 "
    "as the host's copy. forged: slot 1, awake, asks a fire, which the host must refuse. The host says "
    "'rig: VERDICT bedfire PASS|FAIL|INVALID'. It MUTATES the world.")
CFG_FLAG(bed_fire_off, "bed_fire_off", "dev", false, "VOTVCOOP_BED_FIRE_OFF",
    "Developer red of the bed fire drill's ask arm (the client): a client's cigarette fire in the bed is not asked of the "
    "host and stays the client's alone, as before (coop/world/bed_fire).")
CFG_FLAG(bed_fire_judge_off, "bed_fire_judge_off", "dev", false, "VOTVCOOP_BED_FIRE_JUDGE_OFF",
    "Developer red of the bed fire drill's forged arm (the host): a client's fire ask is started unjudged, whether its "
    "sender rested or stands by its bed (coop/world/bed_fire).")
