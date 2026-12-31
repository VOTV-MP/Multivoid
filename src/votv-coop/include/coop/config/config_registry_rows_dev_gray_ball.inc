// coop/config/config_registry_rows_dev_gray_ball.inc -- the [dev] rows of the Gray's and the scout ball's drill and its red
// arm. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The
// entry forms are config_registry_rows.inc's.

CFG_FLAG(gray_ball_drill, "gray_ball_drill", "dev", false, "VOTVCOOP_GRAY_BALL_DRILL",
    "Drill (host and ONE client): the host bears a Gray and a scout ball beside slot 1, which says whether each copy's "
    "mesh hangs on its spring arm and how often the Gray hummed and the ball chattered there, once that decides. "
    "Ends on 'rig: VERDICT gray-ball'; a bound says INVALID. Red arm: creature_present_off on the client. It MUTATES "
    "the world.")
CFG_FLAG(creature_present_off, "creature_present_off", "dev", false, "VOTVCOOP_CREATURE_PRESENT_OFF",
    "Red arm of gray_ball_drill, on the client: a Gray's and a scout ball's copies stay as their refused BeginPlay left "
    "them, off the arm and silent.")
