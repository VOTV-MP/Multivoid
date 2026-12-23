// coop/config/config_registry_rows_dev_cookier.inc -- the [dev] rows of the Cookier's walk (coop/world/cookier_sync): the
// drill and its red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(cookier_walk_off, "cookier_walk_off", "dev", false, "VOTVCOOP_COOKIER_WALK_OFF",
    "Developer red arm of the Cookier drill, set on every peer: never set. The Cookier walks on the host alone, as before: "
    "the drill must say FAIL.")
CFG_ENUM(cookier_drill, "cookier_drill", "dev", "off", "off|run", "VOTVCOOP_COOKIER_DRILL",
    "Drill (every peer, three players): the host's Cookier is every player's. The host runs the placed Cookier's runTrigger "
    "before slot 2 joins: slot 1, and slot 2 at its join, must each see one copy, shown, moving, stepping and near the "
    "host's, and its own placed Cookier must not walk (the save of a mid-walk join sets it going). The host then puts the walk at its last point: once its Cookier hides, both copies must be gone. The host says "
    "`rig: VERDICT cookier PASS|FAIL|INVALID`; a bound passing says INVALID. Red cookier_walk_off. Lines tagged "
    "[COOKIER-DRILL].")
