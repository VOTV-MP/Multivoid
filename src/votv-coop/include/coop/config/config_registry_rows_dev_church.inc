// coop/config/config_registry_rows_dev_church.inc -- the [dev] rows of the angry church lane (coop/world/church_state_sync):
// its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(church_sync_off, "church_sync_off", "dev", false, "VOTVCOOP_CHURCH_SYNC_OFF",
    "Developer red arm of the church drill's host arm (BOTH peers): never set. The lane takes no watch on the church's "
    "updEyes, so the host sends nothing and a client's church keeps the anger and harvests it loaded: the drill must say FAIL.")
CFG_ENUM(church_drill, "church_drill", "dev", "off", "off|host|join", "VOTVCOOP_CHURCH_DRILL",
    "Drill (every peer, the same value; host, slot 1 and, for join, slot 2 joining after slot 1's join window): the angry "
    "church's anger and harvests are the host's. The host flips its church's anger and adds three harvests through the "
    "church's own updEyes; the verdict is 'rig: VERDICT church PASS|FAIL|INVALID' on the host, judged at the client's word, "
    "a bound passing says INVALID. host: slot 1's church must read the host's (red church_sync_off on both). join: the host "
    "changes its church before slot 2 joins, and slot 2's must read it: its world is the host's save, so no red (the lane "
    "sends a joiner nothing). Lines tagged [CHURCH-DRILL].")
