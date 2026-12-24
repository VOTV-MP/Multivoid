// coop/config/config_registry_rows_dev_engine_holes.inc -- the [dev] row of the engine holes drill
// (coop/dev/engine_holes_drill.h). Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(engine_holes_drill, "engine_holes_drill", "dev", "off", "off|on", "VOTVCOOP_ENGINE_HOLES_DRILL",
    "Drill (BOTH peers, one guest): the guest judges, on the host's body, a settings apply with hide playermodel on, "
    "the five BeginPlay timers and the Mesh slot's bone refresh, then releases W under a modal window over the world, "
    "then runs the game's own Exit; the host judges how the guest's slot closed. The guest's game QUITS at the end. "
    "Lines 'engine-holes: <leg> PASS|FAIL|INVALID'; the host's verdict is 'rig: VERDICT engine-holes "
    "PASS|FAIL|INVALID' with each leg's answer.")
