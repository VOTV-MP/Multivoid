// coop/config/config_registry_rows_dev_kerfus_wheel.inc -- the [dev] rows of the Kerfus wheel's drill
// (coop/dev/kerfus_wheel_drill.h) and its red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(kerfus_wheel_drill, "kerfus_wheel_drill", "dev", false, "VOTVCOOP_KERFUS_WHEEL_DRILL",
    "Drill of the plain kerfur's wheel (the host and client 1; `rig: VERDICT kerfus_wheel`): the wheel keeps by a body that "
    "jumps, a Kerfus dragged by its wheel by the host, then the guest, off and on, stands in one place on both games, "
    "and a record of it that lands late switches nothing on the guest (red: fieldmask_client_keep_off on the guest). "
    "It MUTATES the world.")
CFG_ENUM(kerfus_wheel_red, "kerfus_wheel_red", "dev", "off", "off|hold|seat", "VOTVCOOP_KERFUS_WHEEL_RED",
    "Developer red arm of the Kerfus wheel's drill (FAIL). hold -- a hold of the wheel streams the wheel, which no peer "
    "knows. seat -- a wheel left behind stays there.")
