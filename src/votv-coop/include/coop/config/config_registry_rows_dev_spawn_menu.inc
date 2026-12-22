// coop/config/config_registry_rows_dev_spawn_menu.inc -- the [dev] rows of the spawn menu drill and its red arm.
// Included by config_registry_rows_dev.inc beside the rights drill's rows. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(spawn_menu_drill, "spawn_menu_drill", "dev", "off", "off|story|sandbox", "VOTVCOOP_SPAWN_MENU_DRILL",
    "Drill (BOTH peers, with drill_cursor=1): the spawn menu's switch, the host's Count and Spawn at, and what a guest "
    "does not get. story runs in a new game: the key opens nothing with the switch off, the host's switch holds the menu "
    "up with the key, Count 5 at the guest bears five, a guest the host allows gets a trimmed menu whose click the host "
    "makes, and the right going or the pause menu closes it. sandbox runs in a Sandbox world (the host's fresh one under "
    "new_game_mode=sandbox): a guest's menu is the game's own and the host's has the strip. Lines tagged "
    "[SPAWN-MENU-DRILL]; the verdict is 'rig: VERDICT spawn-menu PASS|FAIL|INVALID'.")
CFG_ENUM(spawn_menu_break, "spawn_menu_break", "dev", "none", "none|ask", "VOTVCOOP_SPAWN_MENU_BREAK",
    "Developer red arm: never set (CLIENT). ask leaves a guest's click in a menu the mod opened to run in the guest's "
    "own game. It acts only in a process the test rig started. The spawn menu drill's step for it must FAIL.")
