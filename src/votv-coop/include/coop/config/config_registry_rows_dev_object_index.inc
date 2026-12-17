// coop/config/config_registry_rows_dev_object_index.inc -- the [dev] rows of the object index's class-callback probe and its red
// arm. Included by config_registry_rows_dev.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(object_index_probe, "object_index_probe", "dev", "off", "off|classes", "VOTVCOOP_OBJECT_INDEX_PROBE",
    "Probe, on either peer: at its world-ready the peer adds a second listener with class callbacks to the object index, beside "
    "the scan hub's, counts the classes it meets at the add and the ones that appear live until the peer is joined, and reads the "
    "hub's counters across it. Says 'rig: VERDICT oiprobe-host|oiprobe-client PASS|FAIL|INVALID': PASS when the add met at least "
    "1000 classes, at least one appeared live, the hub held every one of those and kept hearing births. Read-only.")
CFG_FLAG(object_index_single_slot, "object_index_single_slot", "dev", false, "VOTVCOOP_OBJECT_INDEX_SINGLE_SLOT",
    "Developer red arm of object_index_probe: never set. A listener added with class callbacks silences every earlier "
    "listener's class callbacks (the one-slot observer the index had before its listeners fanned out), so the scan hub stops "
    "classifying and the probe says 'rig: VERDICT oiprobe-<host|client> FAIL'.")
