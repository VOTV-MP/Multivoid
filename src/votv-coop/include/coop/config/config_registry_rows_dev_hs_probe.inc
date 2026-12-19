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
CFG_FLAG(hs_bind_red, "hs_bind_red", "dev", false, "VOTVCOOP_HS_BIND_RED",
    "RED of the host intent (coop/session/host_intent): the bind of an armed intent to the game's lib_C::loadLevel refuses, as if "
    "the game's load had not come from the armed Play, so the load drops the intent (`hs: intent dropped (loadLevel did not "
    "bind)`) and no session starts. Read once per process. A run with it on must end on that line; it changes no setting.")
CFG_FLAG(hs_arm_from_env, "hs_arm_from_env", "dev", false, "VOTVCOOP_HS_ARM_FROM_ENV",
    "With hs_probe: the Play on the slot screen is the host intent's (coop/session/host_intent), armed on hs_probe_slot with the "
    "net.topology, net.lobby_locked and net.lobby_password values, not the plain Play. The probe then ends on the intent: PASS when "
    "it is consumed and `rig: READY hosting` follows, FAIL the moment it is dropped. Off, the Play is plain and the probe ends PASS "
    "on `hs: world ready, no intent`, FAIL if any intent is consumed.")
CFG_FLAG(hs_probe_host, "hs_probe_host", "dev", false, "VOTVCOOP_HS_PROBE_HOST",
    "With hs_probe: the walk to the slot screen goes on through the product's own controls, not a direct call: after the slot row it "
    "presses the Host this game bar (ui/host_bar) and then the session window's Host (ui/host_session_settings), whose values are "
    "the net.lobby_* rows, and the probe ends as hs_arm_from_env's does (PASS when the intent is consumed and `rig: READY hosting` "
    "follows, FAIL the moment it is dropped). Needs no hs_arm_from_env.")
