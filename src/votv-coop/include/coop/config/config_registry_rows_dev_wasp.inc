// coop/config/config_registry_rows_dev_wasp.inc -- the [dev] rows of the wasp drill (coop/dev/wasp_drill) and its red arms
// (coop/creatures/wasp_hunt). Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(wasp_drill, "wasp_drill", "dev", "off", "off|run|three", "VOTVCOOP_WASP_DRILL",
    "Drill (every peer), a woken wasp nest beside a guest while the host is far (coop/creatures/wasp_hunt): the host goes "
    "to the KPP gate, lays a nest by guest 1 and wakes it. The nest must bear a swarm, the swarm must reach the guest, "
    "and its copy must live as long as it and sting the guest's own player. three: a second guest must be in first. The host says `rig: VERDICT wasp "
    "PASS|FAIL|INVALID`; a bound passing says INVALID. Lines tagged [WASP-DRILL].")
CFG_ENUM(wasp_red, "wasp_red", "dev", "off", "off|nest|swarm|life", "VOTVCOOP_WASP_RED",
    "Developer red arms of the wasp drill (the HOST): never set. nest: a nest reads the host's own player, so it bears no "
    "swarm for the guest. swarm: a swarm does, so it flies off to the host. life: a swarm is "
    "sent without the seconds it lives, so a guest's copy dies early. Each must make the drill say FAIL.")
