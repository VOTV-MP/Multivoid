// coop/config/config_registry_rows_dev_dead_body.inc -- the [dev] rows of the drill of a dead player's body on the other
// screens (coop/dev/dead_body_drill). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(dead_body_drill, "dead_body_drill", "dev", "off", "off|green|red|life_red|late", "VOTVCOOP_DEAD_BODY_DRILL",
    "Drill (every peer, the same value): slot 1 dies, and every other peer must see its body lie while it is dead and "
    "stand once it wakes. The verdict is 'rig: VERDICT dead-body PASS|FAIL|INVALID'; a bound passing says INVALID. "
    "green: slot 1 first lies down alive and gets up. late: slot 2 joins again while slot 1 is dead. red and life_red "
    "(developer red arms, never set otherwise): a death leaves the ragdoll bit out, or keeps the health in the pose.")
CFG_INT(dead_body_viewers, "dead_body_viewers", "dev", 1, 1, 15, "VOTVCOOP_DEAD_BODY_VIEWERS",
    "The dead body drill: how many players other than slot 1 the run has, the host counted; all must be in the world "
    "before slot 1 dies.")
