// coop/config/config_registry_rows_dev_erie.inc -- the [dev] rows of the living Erie's lane: its drill and red arms. Included
// by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(erie_gate_off, "erie_gate_off", "dev", false, "VOTVCOOP_ERIE_GATE_OFF",
    "Developer red arm of the Erie drill (the CLIENT): never set. A client's feed, hit, cut and pick-up of its copy of the "
    "host's living Erie run on that copy and ask nothing of the host, so the drill's feed, hit, cut and join arms must say "
    "FAIL at the host (no ask reached the host) and its pickup arm FAIL at the client (the pick-up dragged its copy off).")
CFG_FLAG(erie_reach_off, "erie_reach_off", "dev", false, "VOTVCOOP_ERIE_REACH_OFF",
    "Developer red arm of the Erie drill's forged arm (the HOST): never set. The host runs a client's ask on a living Erie "
    "whatever its distance from the sender, so the forged hit of the Erie 40 m off runs and the drill must say FAIL.")
CFG_FLAG(erie_twin_keep, "erie_twin_keep", "dev", false, "VOTVCOOP_ERIE_TWIN_KEEP",
    "Developer red arm of the Erie drill's join arm (the JOINER): never set. A joiner keeps the living Eries its own save load "
    "made beside the host's mirrors, so the drill must say FAIL (this client minted an Erie of its own).")
CFG_FLAG(erie_rows_off, "erie_rows_off", "dev", false, "VOTVCOOP_ERIE_ROWS_OFF",
    "Developer red arm of the Erie drill's mirror arm (the CLIENT): never set. The spawn authority leaves the Erie family's "
    "rows out, so the copy's own fireDamage past its life ends it on the client and the drill must say FAIL.")
CFG_ENUM(erie_drill, "erie_drill", "dev", "off", "off|mirror|feed|hit|cut|pickup|forged|join", "VOTVCOOP_ERIE_DRILL",
    "Drill (the HOST and the acting client, the same value): the living Erie is the host's. The host lays an Erie hold "
    "2.5 m ahead of its player; its begin play mints a living Erie, which the host names to slot 1 (slot 2 in join) once "
    "an element id stands for it. Each verdict is 'rig: VERDICT erie PASS|FAIL|INVALID'; a bound passing says INVALID. "
    "mirror: the client says PASS when the host's Erie stands here as a mirror, no Erie no element names stands near it, "
    "and its copy stands through its own fireDamage past its life (the burn that mints a trash clump and ends an Erie). "
    "feed, hit, cut: the client's director walks it to its copy, which it feeds a cheese (playerUsedOn), hits (addDamage) "
    "or cuts (slice) through the copy's own body; the host says PASS when its Erie ran the act for that slot, FAIL when no "
    "ask reached it or it refused one. pickup: the client says PASS when its pick-up (action 7) was cancelled and its "
    "copy stays. forged: the host also lays a hold 40 m off; the client sends a hit of an Erie no element names, a hit of "
    "the far Erie and a malformed ask, and the host says PASS when each is refused by its own reason and no hit ran. "
    "join: run with client 1 off and client 2 on; the late joiner says the mirror check, then feeds its copy as in feed. "
    "Reds: erie_rows_off (mirror, client), erie_gate_off (feed, hit, cut, pickup; client), erie_twin_keep (join, the joiner), "
    "erie_reach_off (forged, host).")
