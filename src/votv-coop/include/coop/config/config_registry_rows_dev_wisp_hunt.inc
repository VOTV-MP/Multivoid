// coop/config/config_registry_rows_dev_wisp_hunt.inc -- the [dev] rows of the killer wisp's drills
// (coop/dev/wisp_hunt_drill, coop/dev/wisp_beam_drill), included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(wisp_hunt_drill, "wisp_hunt_drill", "dev", "off", "off|hunt|move_off|answer_off|hold_off|host|alone|two|protect_off",
    "VOTVCOOP_WISP_HUNT_DRILL",
    "Drill (every peer, the same value; MUTATES the world): the host makes killer wisps and judges their hunt, of slot 1 or "
    "of itself (alone: a host with no guest). The verdict is 'rig: VERDICT wisphunt PASS|FAIL|INVALID'. move_off, "
    "answer_off, hold_off and protect_off (developer red arms, never set otherwise) take one of the host's measures away.")
CFG_FLAG(wisp_beam_drill, "wisp_beam_drill", "dev", false, "VOTVCOOP_WISP_BEAM_DRILL",
    "Drill (every peer; MUTATES the world): the host makes one harmless killer wisp, and each client measures the ends of its "
    "three beams from the limbs they belong to. The client says 'rig: VERDICT wisp-beams PASS|FAIL|INVALID'. Red: wisp_red=no_beams.")
