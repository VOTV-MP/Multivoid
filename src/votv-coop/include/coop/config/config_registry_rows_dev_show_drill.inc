// coop/config/config_registry_rows_dev_show_drill.inc -- the [dev] rows of the creature shows' drill and its red arms,
// included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(show_drill, "show_drill", "dev", "off",
    "off|on|alone|looks",
    "VOTVCOOP_SHOW_DRILL",
    "[dev] The drill of the creature shows, read once per process by coop/dev/show_red.h: what a host creature shows "
    "against what its copy on a guest played. on (BOTH peers, VOTVCOOP_CAN_DIR on both, one rejoin of the guest; "
    "MUTATES the world: creatures raised and destroyed, the clock, a sound set to loop in memory), alone (one host "
    "with no guest) and looks (BOTH peers, one rejoin of the guest: whether a guest's copies look like the host's "
    "creatures) end with `rig: VERDICT show PASS|FAIL|INVALID`.")
CFG_ENUM(show_drill_red, "show_drill_red", "dev", "none",
    "none|mark|nosend|states|held|birth|reveal|aged|noskin|bornshown|climbzero|nohound|keepsolid",
    "VOTVCOOP_SHOW_DRILL_RED",
    "[dev] The red arms of show_drill, honoured only in a process the test rig started: mark (an entry the copy runs "
    "is shown too), nosend (no show goes on the wire), states (a joiner is sent no state), held (a guest holds no "
    "state for a copy not bound), birth (an act kept for a birth is not sent), reveal (the curtain shows a hidden "
    "copy), aged (a montage held for a copy is played as it was sent), and for looks noskin (no skin is sent), "
    "bornshown (a copy is not born hidden), climbzero (a copy's climb starts at its beginning), nohound (no hidden "
    "look of a fossilhound is sent) and keepsolid (the curtain gives a copy its collision whatever the host says).")
