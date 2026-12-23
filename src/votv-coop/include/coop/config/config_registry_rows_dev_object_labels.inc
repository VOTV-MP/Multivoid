// coop/config/config_registry_rows_dev_object_labels.inc -- the [dev] rows of the object labels: what each label says, how far
// they reach, and their drill (coop/dev/object_labels_drill). The switch itself, object_overlay, stands in
// config_registry_rows_dev.inc. Included by config_registry_rows_dev_siblings.inc, so these keep their place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(object_overlay_names, "object_overlay_names", "dev", true, nullptr,
    "Object labels: the class and prop row of each object.")
CFG_FLAG(object_overlay_net, "object_overlay_net", "dev", true, nullptr,
    "Object labels: the element id, mirror or local or untracked, and the key suffix.")
CFG_FLAG(object_overlay_phys, "object_overlay_phys", "dev", false, nullptr,
    "Object labels: sim or rest, with the static, frozen and sleep save flags.")
CFG_FLAG(object_overlay_health, "object_overlay_health", "dev", true, nullptr,
    "Object labels: health of creatures and props, and the pool of a decal.")
CFG_INT(object_overlay_radius, "object_overlay_radius", "dev", 25, 5, 100, nullptr,
    "Object labels: how far from the camera an object is labelled, in metres.")
CFG_ENUM(object_labels_drill, "object_labels_drill", "dev", "off", "off|on|red", "VOTVCOOP_OBJECT_LABELS_DRILL",
    "Drill (a host alone with devkeys and drill_cursor, 'rig: VERDICT object_labels PASS|FAIL|INVALID'): the object labels "
    "are turned on and read back from the screen: the nearest one stands at its actor and says its class, the net line "
    "leaves and returns with its row, the Tools window's On check takes the labels off and back, and closing the window "
    "gives the cursor and the look back. red: every label stays at the screen's corner, so the first place check must FAIL.")
