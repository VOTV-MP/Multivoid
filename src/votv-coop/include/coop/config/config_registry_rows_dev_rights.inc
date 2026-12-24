// coop/config/config_registry_rows_dev_rights.inc -- the [dev] rows of the rights drill and its red arm. Included by
// config_registry_rows_dev.inc beside the cheat drill's rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(rights_drill, "rights_drill", "dev", "off", "off|sandbox|story", "VOTVCOOP_RIGHTS_DRILL",
    "Drill (BOTH peers): who may use the Sandbox menu and the cheat tools. sandbox runs in a Sandbox world (the host's "
    "fresh one under new_game_mode=sandbox): a denied player's spawn menu key, cheat menu key and toolgun are refused; by "
    "default the key opens the menu and a click is born on both peers; an open menu closes when the host denies and a "
    "click makes nothing; allowed by name while the setting is no, the key opens again and the cheat menu's stays refused; "
    "a raw cheat request is refused; a creature in the game's own menu is refused without the right and asked of the host "
    "with it. story runs in a new game: the key opens nothing and a raw request is refused until "
    "the setting is yes. Lines tagged [RIGHTS-DRILL]; the verdict is 'rig: VERDICT rights PASS|FAIL|INVALID'.")
CFG_ENUM(sandbox_gate_break, "sandbox_gate_break", "dev", "none", "none|key|click|cheatkey|gun|close",
    "VOTVCOOP_SANDBOX_GATE_BREAK",
    "Developer red arm: never set (CLIENT). Leaves one refusal of a player without the right out: key the spawn menu's "
    "key, click the menu's click, cheatkey the cheat menu's key, gun the toolgun's use, close the closing of an open "
    "menu. It acts only in a process the test rig started. The rights drill's step for it must FAIL.")
