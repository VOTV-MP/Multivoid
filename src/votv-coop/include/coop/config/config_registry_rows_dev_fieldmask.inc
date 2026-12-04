// coop/config/config_registry_rows_dev_fieldmask.inc -- the [dev] rows of the record field-mask drill: the drill and its four
// red arms. Included by config_registry_rows_dev_siblings.inc after the roach rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(fieldmask_drill, "fieldmask_drill", "dev", "off", "off|camera|kerfus|drop|clientkeep", "VOTVCOOP_FIELDMASK_DRILL",
    "Drill, a client's record intent against the fields a lane owns; set the same value on the host and on BOTH clients "
    "(run it with the rig's --observer; the host judges and says `rig: VERDICT fieldmask-<arm>`). camera and kerfus: the "
    "host spawns the prop (a camera first has both bits turned on by the lane's own paths, so an emptied group differs from it); the first client writes every owned field of its copy to a value the host does not hold "
    "(the camera's active and isLight and, riding with them, its name; the kerfus's active, searching and energy) and "
    "sends its record; the host reads its own copy at the land and must hold its own values, the second client must read "
    "the host's values off the host's re-publish, then the first client sends a record whose owned groups are empty and "
    "both must hold again. drop: the first client takes a camera into its hand with the owned bits set against the "
    "class default and throws it; the awaited drop's record must land them on the host's new prop. clientkeep: on a prop_arirGun_C the drill declares "
    "`fired` an every-peer field and `opened` a host-only one; the first client writes both bits of its copy against the host's, the host "
    "publishes its record, and at the land the client's `fired` must still be its own while its `opened` takes the host's. "
    "Lines tagged [FIELDMASK]. Run it on a fresh host world.")

CFG_FLAG(fieldmask_off, "fieldmask_off", "dev", false, "VOTVCOOP_FIELDMASK_OFF",
    "Drill red (the host, with fieldmask_drill=camera|kerfus on all three peers): 1 lands a client's record intent "
    "without keeping the host's own values at the owned fields, so the host's read at the land must FAIL. "
    "0 = the keep runs, as designed.")

CFG_FLAG(fieldmask_republish_raw, "fieldmask_republish_raw", "dev", false, "VOTVCOOP_FIELDMASK_REPUBLISH_RAW",
    "Drill red (the host, with fieldmask_drill=camera|kerfus on all three peers): 1 re-publishes the client's own bytes "
    "after the land instead of the host's copy, so the second client's read of the owned fields must FAIL. "
    "0 = the host re-publishes its own copy, as designed.")

CFG_FLAG(fieldmask_mask_drop, "fieldmask_mask_drop", "dev", false, "VOTVCOOP_FIELDMASK_MASK_DROP",
    "Drill red (the host, with fieldmask_drill=drop on all three peers): 1 masks the record the host awaits from a dropper "
    "too, so the dropped camera lands the host's own bits and the drop arm must FAIL on `an honest drop's record was "
    "masked`. 0 = the awaited record is exempt, as designed.")

CFG_FLAG(fieldmask_client_keep_off, "fieldmask_client_keep_off", "dev", false, "VOTVCOOP_FIELDMASK_CLIENT_KEEP_OFF",
    "Drill red (a CLIENT, with fieldmask_drill=clientkeep on all three peers): 1 builds no keep when the client applies the host's "
    "record, so a field a lane owns on every peer takes the host's value and the clientkeep arm must FAIL on `a host record wrote a "
    "field owned on every peer`. 0 = the client keeps its own value of those fields, as designed.")
