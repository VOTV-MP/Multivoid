// coop/config/config_registry_rows_dev_hurt_tint.inc -- the [dev] row of the hurt tint drill (coop/dev/hurt_tint_drill): one row
// for the drill and its red. Included by config_registry_rows_dev_siblings.inc, so it keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(hurt_tint_drill, "hurt_tint_drill", "dev", "off", "off|on|red", "VOTVCOOP_HURT_TINT_DRILL",
    "Drill (TWO players, the host judges, 'rig: VERDICT hurt-tint PASS|FAIL|INVALID'; run it with hurt_flash_gc_probe=1): the "
    "host hits its puppet of the guest and reads every slot of the body red and back, the targets' pixels, a skin change under "
    "the red, a picture that is not square, a skin with holes, a white skin and night. red: the tint leaves the picture parameter alone, so "
    "the first slot check must FAIL.")
