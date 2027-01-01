// coop/config/config_registry_rows_dev_story.inc -- the [dev] row of the story events' drill (coop/dev/story_drill.h).
// Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(story_drill, "story_drill", "dev", "off", "off|world|halloween", "VOTVCOOP_STORY_DRILL",
    "Drill of what story events, the Ariral ship, the Antibreather's cave and the Halloween pumpkins play and show on a "
    "guest's machine (`rig: VERDICT story`): the host and client 1, client 1 rejoined once (VOTVCOOP_CAN_DIR). world "
    "needs a fresh story world; halloween a fresh world with new_game_mode=halloween. It MUTATES the world.")
