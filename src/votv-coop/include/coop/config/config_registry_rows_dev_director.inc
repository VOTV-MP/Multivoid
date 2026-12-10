// coop/config/config_registry_rows_dev_director.inc -- the [dev] rows that prove the bot director's stuck hop without a
// long walk. Included by config_registry_rows_dev_siblings.inc after its last row, as _dev_cremator.inc is, so the rows
// keep their place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(director_stuck_inject, "director_stuck_inject", "dev", false, "VOTVCOOP_DIRECTOR_STUCK_INJECT",
    "Developer drill knob of the director's stuck watchdog: never set. From the first tick of each walk the director "
    "stops feeding the walker movement input, so it stands still; after 8 s the watchdog says STUCK ('director: STUCK') "
    "and hops it onto a checked stand ('director: STUCK -- hopped'), which clears the knob for that walk, so the walk "
    "then finishes. Walks that the stage places beside the goal are short, so it stands from the start and not from "
    "20 m out.")
CFG_FLAG(director_stuck_hop_off, "director_stuck_hop_off", "dev", false, "VOTVCOOP_DIRECTOR_STUCK_HOP_OFF",
    "Developer red arm of the stuck hop: never set. The watchdog says STUCK but does not hop, so with "
    "director_stuck_inject the walker stands for a second window and the second STUCK ends the walk with the goal "
    "failed (reason 'stuck'), which the drill reads as its walk step failing.")
