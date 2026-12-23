// coop/config/config_registry_rows_dev_cookier.inc -- the [dev] rows of the Cookier's walk (coop/world/cookier_sync): the
// drill and its red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(cookier_red, "cookier_red", "dev", "off", "off|walk|rows", "VOTVCOOP_COOKIER_RED",
    "Developer red arms of the Cookier drill, set on every peer: never set. walk: the Cookier walks on the host alone, as "
    "before. rows: a client's own runs are not refused, so a joiner's own walks beside the host's. The drill must say FAIL.")
CFG_ENUM(cookier_drill, "cookier_drill", "dev", "off", "off|run", "VOTVCOOP_COOKIER_DRILL",
    "Drill (every peer, three players): the host's Cookier is every player's. The host runs the placed Cookier's runTrigger "
    "before slot 2 joins: slot 1, and slot 2 at its join, must each see one copy, shown, moving, stepping and near the "
    "host's, and its own placed Cookier must not walk (the save of a mid-walk join sets it going). The host then puts the walk at its last point: once its Cookier hides, both copies must be gone. The host says "
    "`rig: VERDICT cookier PASS|FAIL|INVALID`; a bound passing says INVALID. Reds cookier_red. Lines tagged "
    "[COOKIER-DRILL].")
