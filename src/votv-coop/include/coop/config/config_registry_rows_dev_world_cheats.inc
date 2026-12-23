// coop/config/config_registry_rows_dev_world_cheats.inc -- the [dev] rows of the world_cheats drill and its two red arms.
// Included by config_registry_rows_dev.inc beside the cheat drill's rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(world_cheats_drill, "world_cheats_drill", "dev", "none", "none|off|on|own|join|sandbox|solo",
    "VOTVCOOP_WORLD_CHEATS_DRILL",
    "Drill (every peer): net.cheats, start it off (net.cheats=0) with the host's net.allow_player_cheats=yes. off (two "
    "guests): every cheat door refuses on the host and the guest, F1 and an event key stay the game's, /tphere is read by "
    "a third player. on (one guest): the host turns it on and off again, and the camera, the spawn menu switch and the "
    "Tools window end. own (one guest with net.cheats=1): refused all the same. join (two guests): the join line once, and "
    "none when it goes off while the second loads. sandbox (one guest, new_game_mode=sandbox): the host's spawn menu "
    "has no strip with cheats off, one with them on, none again. solo (no session). Lines tagged [WCHEATS-DRILL]; "
    "the verdict is 'rig: VERDICT world_cheats PASS|FAIL|INVALID'.")
CFG_FLAG(cheats_gate_off, "cheats_gate_off", "dev", false, "VOTVCOOP_CHEATS_GATE_OFF",
    "Developer red arm: never set. The cheat switch is not asked: every door reads it as on. It acts only in a process the "
    "test rig started. world_cheats_drill=off must FAIL.")
CFG_FLAG(cheats_own_row, "cheats_own_row", "dev", false, "VOTVCOOP_CHEATS_OWN_ROW",
    "Developer red arm: never set (CLIENT). A guest reads his own net.cheats line in place of the host's value. It acts "
    "only in a process the test rig started. world_cheats_drill=own must FAIL.")
