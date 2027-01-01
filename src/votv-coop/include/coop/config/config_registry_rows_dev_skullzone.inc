// coop/config/config_registry_rows_dev_skullzone.inc -- the [dev] rows of the skull ritual lane (coop/world/skullzone_sync):
// its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(skullzone_off, "skullzone_off", "dev", false, "VOTVCOOP_SKULLZONE_OFF",
    "Developer red arm of the skull ritual drill's host and client arms (BOTH peers): never set. The lane takes no watch, so "
    "every copy decides its own ritual as before: a client's zone neither follows the host's activation and portal nor "
    "refuses its own Activate, and the drill must say FAIL.")
CFG_FLAG(skullzone_join_off, "skullzone_join_off", "dev", false, "VOTVCOOP_SKULLZONE_JOIN_OFF",
    "Developer red arm of the skull ritual drill's join arm (the HOST): never set. A joiner is sent nothing of the ritual at "
    "its world-ready, so its zone stays idle and the drill must say FAIL (the joiner's zone active=0 portal=0).")
CFG_ENUM(skullzone_drill, "skullzone_drill", "dev", "off", "off|host|client|join", "VOTVCOOP_SKULLZONE_DRILL",
    "Drill (every peer, the same value; host, slot 1 and, for join, slot 2 joining after slot 1's join window): the skull "
    "ritual is the host's. The level's skull zone must be idle at the start; the verdict is 'rig: VERDICT skullzone "
    "PASS|FAIL|INVALID' on the host, at the word it judges, a bound passing says INVALID. The hellportal achievement is "
    "refused on every peer. host: the host runs its zone's Activate, then its bhole, and after each slot 1 reads its own zone: "
    "active, then its portal shown; then the host runs succIn and, once its zone is gone, slot 1's must be gone too, holding "
    "no reward of its own and exactly the host's one (red skullzone_off on both). client: "
    "slot 1 runs its own zone's Activate, which must be refused: its zone stays idle, as the host's does (red skullzone_off on "
    "both). join: the host runs both edges while slot 2 loads, and slot 2's zone must be active with its "
    "portal shown (red skullzone_join_off on the host; a join slower than the ritual says INVALID). Lines tagged [SKULLZONE-DRILL].")
