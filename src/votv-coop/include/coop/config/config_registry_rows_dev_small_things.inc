// coop/config/config_registry_rows_dev_small_things.inc -- the [dev] rows of the small shared things' drill
// (coop/dev/small_things_drill) and its reds. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its
// place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(small_things_drill, "small_things_drill", "dev", "off",
    "off|all|bait|davy|dart|erieball|cook|flicker|debris|rope|hand|sounds|mynet", "VOTVCOOP_SMALL_THINGS_DRILL",
    "Drill (BOTH peers): small things made one for all, each by the game's own verb on the side it is of, the two worlds "
    "compared. The host says `rig: VERDICT small-<stage> PASS|FAIL|INVALID`, and for all `small-all` at the end. "
    "Reds: small_things_red, and prop_act_port_ask_off for bait. "
    "Lines tagged [SMALL-DRILL].")
CFG_ENUM(small_things_red, "small_things_red", "dev", "off", "off|cook", "VOTVCOOP_SMALL_THINGS_RED",
    "Red arm of small_things_drill (BOTH peers): cook leaves a client's food cooker to its own world. Its "
    "stage must FAIL.")
