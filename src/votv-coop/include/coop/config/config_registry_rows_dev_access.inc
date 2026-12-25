// coop/config/config_registry_rows_dev_access.inc -- the [dev] rows of the access drill and its reds, included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(access_drill, "access_drill", "dev", false, "VOTVCOOP_ACCESS_DRILL",
    "Autonomous drill (BOTH peers, two players, VOTVCOOP_CAN_DIR on both, the host listed on a master): the host "
    "changes the password in the Players page's window while the game runs, and the guest leaves and joins by address. "
    "The host judges admission, the guest who is already in and what the list says, and says "
    "`rig: VERDICT access PASS|FAIL|INVALID`. Read by coop/dev/access_drill.h.")
CFG_FLAG(access_shots, "access_shots", "dev", false, "VOTVCOOP_ACCESS_SHOTS",
    "With access_drill, on the HOST: pictures of the Players page and of its password window in coop-screenshots, the step "
    "`lock` in English and the step `right` in Russian (ui.language is set by the drill), with a password of 64 letters in "
    "between. For a full size window; changes no judgement.")
CFG_ENUM(access_red, "access_red", "dev", "none",
    "none|beat|value|stale",
    "VOTVCOOP_ACCESS_RED",
    "Developer red arm of access_drill, on the HOST: never set, and ignored outside a process the test rig started. "
    "beat: the list's heartbeat says nothing of the lock. value: admission judges by the password the session started "
    "with. stale: a join caught between its challenge and its proof by a change has its tag judged.")
