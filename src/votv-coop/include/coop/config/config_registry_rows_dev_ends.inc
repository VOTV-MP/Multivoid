// coop/config/config_registry_rows_dev_ends.inc -- the [dev] rows of the drill of the ends the engine tells four lanes
// (coop/dev/end_drill). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(end_drill, "end_drill", "dev", "off", "off|run|alone", "VOTVCOOP_END_DRILL",
    "Drill of the ends the engine tells the creature, trash, owner-entity and hook lanes: each lane's actor is ended on a "
    "route ProcessEvent does not see, and the other peer's copy must go. A leg with a control first mutes the lane's "
    "handler for that one thing and must see the fault. run (every peer): host and one guest; the host says "
    "'rig: VERDICT end-drill PASS|FAIL|INVALID'. alone (the host, no guest): a creature, a rain clump, an eye and a hook "
    "are ended, no lane's table may still hold one, and the player stays at the controls.")
CFG_ENUM(end_red, "end_red", "dev", "off", "off|deaf", "VOTVCOOP_END_RED",
    "Developer red arm of end_drill (every peer), never set otherwise. deaf mutes all four lanes' end handlers for the "
    "whole run, so the creature leg must say FAIL: the guest's copy of the creature stands after its end was told.")
