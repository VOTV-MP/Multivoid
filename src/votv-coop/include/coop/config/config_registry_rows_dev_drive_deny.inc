// coop/config/config_registry_rows_dev_drive_deny.inc -- the [dev] rows of the drive deny drill (coop/dev/drive_deny_drill):
// its arm and its red. Included by config_registry_rows_dev_siblings.inc after the basement move's rows, so each row keeps
// its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(drive_deny_drill, "drive_deny_drill", "dev", false, "VOTVCOOP_DRIVE_DENY_DRILL",
    "Drill, a denied rack take whose drive's row came first; set on BOTH peers, and VOTVCOOP_CAN_DIR on both. The host drops "
    "an empty drive rack; the client spawns a drive carrying a row, which is what a take from the rack gives, and the host "
    "takes its row; the host gives the rack's slot that row, empties it as the take that won, and sends the loser's take for "
    "that slot (slot 1) through the rack lane's own receive entry: the lane must run its deny, the host must destroy the "
    "drive at it, and the client's copy must go too: 'rig: VERDICT drive-deny PASS|FAIL|INVALID'. It MUTATES the world (a "
    "rack and a drive are made). Run it on a fresh host world.")
CFG_FLAG(drive_take_reap_off, "drive_take_reap_off", "dev", false, "VOTVCOOP_DRIVE_TAKE_REAP_OFF",
    "Developer red arm of the drive deny drill: never set; the host. A denied rack take finds no drive among the rows the "
    "host took lately, so the loser's drive stands and the drill must FAIL at the host's reading of it.")
