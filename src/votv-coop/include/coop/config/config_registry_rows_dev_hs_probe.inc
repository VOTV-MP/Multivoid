// coop/config/config_registry_rows_dev_hs_probe.inc -- the [dev] rows of the host-start probe (coop/dev/hs_probe): its switch
// and the slot it plays. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(hs_probe, "hs_probe", "dev", false, "VOTVCOOP_HS_PROBE",
    "Measure probe (one peer at the main menu, no session, drill_cursor on), and it PLAYS a save: it presses the game's own "
    "Start game, Story and the slot row named by hs_probe_slot, logs the slot screen's widget geometry and whether "
    "ui_saveSlots_C::Construct fired, then calls the Play stub on the slot screen and logs what the game keeps around "
    "lib_C::loadLevel and when the world reads Gameplay, with the script gate held and its calls counted. "
    "It ends on `rig: VERDICT hs-probe DONE` (a measure has no red). No verdict on the product; changes no setting.")
CFG_STRING(hs_probe_slot, "hs_probe_slot", "dev", "", "VOTVCOOP_HS_PROBE_SLOT", false,
    "The hs_probe's slot: the full slot name as the game's slot list holds it (the rig's RIG_SLOT, e.g. s_test_screens2). "
    "Empty ends the probe at once.")
