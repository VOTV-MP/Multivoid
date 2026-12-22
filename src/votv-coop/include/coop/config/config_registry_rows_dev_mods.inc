// coop/config/config_registry_rows_dev_mods.inc -- the [dev] rows of the other-mods drill (coop/dev/mods_drill): its switch and
// its red. Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(mods_drill, "mods_drill", "dev", false, "VOTVCOOP_MODS_DRILL",
    "Drill, a hosted world ('rig: VERDICT mods PASS|FAIL|INVALID'): the census of the other mods reads folders the drill plants "
    "under the TEMP folder, in place of the install's. At boot it judges that census against the expected set; at 'hosting' the "
    "game's hint feed must say the line once, say nothing at a second milestone, say it again for a changed version and say "
    "nothing for an emptied set. It gives the row mods_told back.")
CFG_ENUM(mods_drill_red, "mods_drill_red", "dev", "off", "off|no_enabled", "VOTVCOOP_MODS_DRILL_RED",
    "RED of mods_drill: no_enabled leaves enabled.txt unread, so the census misses the mods only it starts and the drill must "
    "end FAIL naming them.")
