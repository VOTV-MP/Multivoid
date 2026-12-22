// coop/config/config_registry_rows_dev_world_rules.inc -- the [dev] rows of the rules window drill
// (coop/dev/world_rules_drill): the drill and its reds. Included by config_registry_rows_dev_siblings.inc, so they keep
// their place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(world_rules_drill, "world_rules_drill", "dev", "off", "off|on", "VOTVCOOP_WORLD_RULES_DRILL",
    "Drill (BOTH peers, 'rig: VERDICT world-rules PASS|FAIL|INVALID'): the Players page's World rules window shows each side "
    "its own lines, the co-op values, the game's list disabled and matching the running rules, which rules differ from the "
    "defaults and a description under the pointer; the window follows a setting the host changes (and gives back) and closes. "
    "The host's run sets one rule off its default: new_game_rules=foodSpoilage=0. Opens the pause menu on both peers.")
CFG_ENUM(world_rules_drill_red, "world_rules_drill_red", "dev", "off", "off|load|defaults", "VOTVCOOP_WORLD_RULES_DRILL_RED",
    "A red of world_rules_drill. load: the game's list is not loaded with the running rules. defaults: the changed line "
    "compares the running rules with themselves. Each must FAIL.")
