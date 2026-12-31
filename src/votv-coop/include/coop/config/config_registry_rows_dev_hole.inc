// coop/config/config_registry_rows_dev_hole.inc -- the [dev] rows of the hole drill (coop/dev/hole_drill). Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(hole_drill, "hole_drill", "dev", "off", "off|open|join|hunt|walk|plain", "VOTVCOOP_HOLE_DRILL",
    "Drill (host and slot 1), the Hole Repair (coop/dev/hole_drill.h): open, slot 1 has the host's parts and grates, its "
    "Igetis goes to the device, and the event stays while slot 1 is there; join, slot 1 joins into the open Hole, has no "
    "twin, and its own controller's box bears it none; hunt, the guards hunt slot 1; walk, slot 1 joins during the Igetis's"
    " walk and walks it from where it stands; plain, one player and no session, whether the game alone finds the grate and "
    "the fence. The host says 'rig: VERDICT hole'. Reds: hole_red, births_red=brings (join: the client), "
    "mirror_brain_red=kavotia_C (open: the client). MUTATES the world.")
CFG_ENUM(hole_red, "hole_red", "dev", "off", "off|parts|igetis|throw|hold|sense|pose|strike|shot|copyhit|aim|walkjoin|box",
    "VOTVCOOP_HOLE_RED",
    "Red arms of the hole drill, on the host but for the three named the client's. open: parts, the room is not mirrored; "
    "igetis, its walk is not sent; throw (client), a copy throws its own capsule; hold, the event ends with a guest there. "
    "join: box (client), its own box runs. walk: walkjoin, a joiner is not sent the walk. "
    "hunt: sense, a guard is not handed a guest; "
    "pose, its gun does not follow its aim far from the host; strike, its shot hurts no guest; shot, its shots are not sent; "
    "copyhit (client), a copy's hit counts; aim, its target is not sent. Each must say 'rig: VERDICT hole FAIL'.")
