// coop/config/config_registry_rows_dev_netstats.inc -- the [dev] row of the network stats drill (coop/dev/netstats_drill): one row
// for the drill and its red. Included by config_registry_rows_dev_siblings.inc, so it keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(netstats_drill, "netstats_drill", "dev", "off", "off|on|red", "VOTVCOOP_NETSTATS_DRILL",
    "Drill (BOTH peers, 'rig: VERDICT netstats PASS|FAIL|INVALID'): the network stats lines come with a second player, change with "
    "the session's numbers, go under the pause menu and with the switch off, and go when the other player leaves. It drives "
    "ui.netstats and gives it back. red: lines that stand take no later numbers, so the change step must FAIL.")
