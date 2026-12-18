// coop/config/config_registry_rows_dev_class_load.inc -- the [dev] row of the class-load probe (coop/dev/class_load_probe.h).
// Included by config_registry_rows_dev_siblings.inc at its end, as _dev_world_kind.inc is, so the row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(class_load_probe, "class_load_probe", "dev", false, "VOTVCOOP_CLASS_LOAD_PROBE",
    "Measure probe (read-only, run on one host from its boot to its world): for every class the object index lists, when it was "
    "listed, when it first read loaded, when its default object was born and when its first other instance was. At the "
    "world-ready and again 60 s later it says 'class-load-probe:' lines: the classes listed, the listed-to-loaded latency "
    "(p50, p95, max, in ms and ticks), the pending set's largest size and the dearest per-tick check, the classes that loaded "
    "with no instance, and ten named classes' four times (or 'never'). Then 'rig: VERDICT classload-probe DONE', or INVALID "
    "when the world never readies. A measure: no PASS or FAIL. Changes nothing.")
