// coop/config/config_registry_rows_dev_look.inc -- the [dev] rows of a Gray's and a scout ball's look on a client
// (ue_wrap/actors/creature_look): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc at its
// end, so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(creature_look_off, "creature_look_off", "dev", false, "VOTVCOOP_CREATURE_LOOK_OFF",
    "Developer red arm of the look drill (a client): never set. A Gray's and a scout ball's copies stay as their refused "
    "BeginPlay left them, off the arm and silent, as before, and the drill must say FAIL.")
CFG_FLAG(look_drill, "look_drill", "dev", false, "VOTVCOOP_LOOK_DRILL",
    "Drill (BOTH peers): the host spawns a Gray and a scout ball beside slot 1, which says 40 s later whether each copy's "
    "mesh hangs on its spring arm and how often the Gray hummed and the ball chattered there. The host says "
    "`rig: VERDICT creature_look PASS|FAIL|INVALID`; a bound says INVALID. Red creature_look_off. Lines tagged [LOOK-DRILL].")
