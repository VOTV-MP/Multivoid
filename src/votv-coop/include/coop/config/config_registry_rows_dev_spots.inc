// coop/config/config_registry_rows_dev_spots.inc -- the [dev] row of the /save command (coop/dev/director/spot_save).
// Included by config_registry_rows_dev_siblings.inc at its end, so the row keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(spots, "spots", "dev", false, "VOTVCOOP_SPOTS",
    "Developer tool for collecting places the bot director can be given: never set by a player. While on, the host's "
    "chat command /save <name> appends the place the host stands at to dev_spots.txt in the mod's data folder, with "
    "whether a bot can be put there and can walk out. A guest's line is refused. While off, the command does not exist.")
