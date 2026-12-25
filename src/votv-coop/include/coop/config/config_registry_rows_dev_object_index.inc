// coop/config/config_registry_rows_dev_object_index.inc -- the [dev] rows of the object index: its class-callback probe and its
// red arm, the red of its share inside a level load, and the check of its answers to the class finders. Included by
// config_registry_rows_dev.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(object_index_probe, "object_index_probe", "dev", "off", "off|classes", "VOTVCOOP_OBJECT_INDEX_PROBE",
    "Probe, on either peer: at its world-ready the peer adds a second listener with class callbacks to the object index, beside "
    "the scan hub's, counts the classes it meets at the add, spawns one prop whose class has no instance yet and reads the hub's "
    "counters across the class's appearance. Says 'rig: VERDICT oiprobe-host|oiprobe-client PASS|FAIL|INVALID': PASS when the add "
    "met at least 1000 classes, the probe heard the new class appear, the hub held it and kept hearing births. The host says its "
    "line after the client's word. Spawns one prop on each peer.")
CFG_FLAG(object_index_single_slot, "object_index_single_slot", "dev", false, "VOTVCOOP_OBJECT_INDEX_SINGLE_SLOT",
    "Developer red arm of object_index_probe: never set. A listener added with class callbacks silences every earlier "
    "listener's class callbacks (the one-slot observer the index had before its listeners fanned out), so the scan hub stops "
    "classifying and the probe says 'rig: VERDICT oiprobe-<host|client> FAIL'.")
CFG_FLAG(index_share_off, "index_share_off", "dev", false, "VOTVCOOP_INDEX_SHARE_OFF",
    "Developer red arm: never set. No ProcessEvent dispatch takes the object index's share inside a level load, only the mod's "
    "frame does, so a class read inside a load is answered before it is listed: with tick_probe=1 its 'late walker' and 'late "
    "clump' counts in a join with pile_defer_drill=check then differ.")
CFG_FLAG(class_index_parity, "class_index_parity", "dev", false, "VOTVCOOP_CLASS_INDEX_PARITY",
    "Probe, on either peer: the object index's answers to the finders against one walk of the object array, for every "
    "class name the walk meets and 20 names no class has, each pass in one frame: 20 s after its world is ready, 60 s "
    "after that, and in the first frame with 500 unapplied births (a level load). Each pass ends on 'class_index parity: "
    "classes=<n> differ=<n> namesake=<n> ms=<n> pass=<which>'; namesake are the differences where the index answered "
    "from another loaded class of a shared name than the walk's, or with nothing because the newest has no instance, "
    "every other one is a 'class_index parity FAIL:' line, and a pass is clean when differ equals namesake. Read-only.")
