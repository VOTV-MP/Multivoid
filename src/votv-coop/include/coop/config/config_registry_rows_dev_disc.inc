// coop/config/config_registry_rows_dev_disc.inc -- the [dev] rows of the disc drills (the full disc's ceiling, the
// module row's intent, two peers' discs in one slot). Included by config_registry_rows_dev.inc after the cremator rows. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(disc_ceiling_32k, "disc_ceiling_32k", "dev", false, "VOTVCOOP_DISC_CEILING_32K",
    "Developer red arm of the full-disc drill: never set. A disc's record and slot ceiling is 32 KB again, as it was "
    "before the transport's own maximum was measured to carry a disc of 32 writes, so a full disc is refused at the "
    "peer that holds it and does not cross.")
CFG_ENUM(disc_race_drill, "disc_race_drill", "dev", "off", "off|race_box|race_laptop|rejoin_same", "VOTVCOOP_DISC_RACE_DRILL",
    "Drill, two peers' discs in one slot; set on BOTH peers, and VOTVCOOP_CAN_DIR on both. race_box -- the host spawns two "
    "discs and both peers insert one into the server box of the lowest id as one word is said (the host's first, the client's "
    "after it, through the game's own insert); the client's disc must come back out of its slot and stand in the world "
    "while both peers' slots keep the host's disc: the client says 'rig: VERDICT disc-race-box FAIL' at once if its disc "
    "is gone, and the host prints PASS|FAIL|INVALID at the birth of the client's disc in its own world. race_laptop -- "
    "the same on the laptop's slot ('disc-race-laptop'). rejoin_same -- the client sends the claim for the disc it holds "
    "again; no refusal and no eject: 'disc-race-same'. A run that meets no contest (one insert found the slot taken) is "
    "INVALID. Red arm: disc_swap_off on the client. Run it on a fresh host world.")
CFG_FLAG(disc_swap_off, "disc_swap_off", "dev", false, "VOTVCOOP_DISC_SWAP_OFF",
    "Developer red arm of the disc race drill: never set. A client whose own disc meets another disc in the host's slot "
    "does not take its disc back out through the game's eject: the host's canonical is written over it, and the disc "
    "is lost, as before the host's slot kept its first disc.")
CFG_FLAG(module_intent_off, "module_intent_off", "dev", false, "VOTVCOOP_MODULE_INTENT_OFF",
    "Developer red arm of the module-row drill: never set. This client's press on an upgrade panel's module row runs "
    "on this machine alone, as it did before the press was an intent: the host never takes it, and its next balance "
    "gives the charge back.")
