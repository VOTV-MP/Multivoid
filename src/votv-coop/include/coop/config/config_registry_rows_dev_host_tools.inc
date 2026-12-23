// coop/config/config_registry_rows_dev_host_tools.inc -- the [dev] rows of the Tools window drill (coop/dev/host_tools_drill):
// the drill and its red. Included by config_registry_rows_dev_siblings.inc, so they keep their place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(host_tools_drill, "host_tools_drill", "dev", "off", "off|on", "VOTVCOOP_HOST_TOOLS_DRILL",
    "Drill (BOTH peers, 'rig: VERDICT host-tools PASS|FAIL|INVALID'): F1 and each tab of the Tools window by its own buttons, "
    "the guest walking off the host first, a change of the cheats right followed while it is up, and nothing left pinned after. "
    "Needs a world that is not Sandbox and whose setting gives a guest no cheats.")
CFG_ENUM(host_tools_drill_red, "host_tools_drill_red", "dev", "off", "off|no_follow|f1_over_dialog|run_it_early",
    "VOTVCOOP_HOST_TOOLS_DRILL_RED",
    "The reds of host_tools_drill. no_follow: the guest's window stops following a change of right before the host takes it "
    "away. f1_over_dialog: a press of F1 goes on past a dialog of the mod. run_it_early: a press on Run it at once after the question "
    "is answered. Each must FAIL.")
