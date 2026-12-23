// coop/config/config_registry_rows_dev_host_tools.inc -- the [dev] rows of the Tools window drill (coop/dev/host_tools_drill):
// the drill and its red. Included by config_registry_rows_dev_siblings.inc, so they keep their place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(host_tools_drill, "host_tools_drill", "dev", "off", "off|on", "VOTVCOOP_HOST_TOOLS_DRILL",
    "Drill (BOTH peers, 'rig: VERDICT host-tools PASS|FAIL|INVALID'): the Tools window's tabs, search, picture, Count box, "
    "Spawn by host and guest, a key catch ended by Escape, a change of the cheats right followed while it is up, and nothing "
    "left pinned after. Needs a world whose setting gives a guest no cheats (not Sandbox).")
CFG_ENUM(host_tools_drill_red, "host_tools_drill_red", "dev", "off", "off|no_follow", "VOTVCOOP_HOST_TOOLS_DRILL_RED",
    "The red of host_tools_drill: the guest's window stops following a change of right before the host takes it away. "
    "Must FAIL.")
