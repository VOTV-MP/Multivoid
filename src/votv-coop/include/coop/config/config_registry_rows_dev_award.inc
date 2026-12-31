// coop/config/config_registry_rows_dev_award.inc -- the [dev] rows of the awards drill (coop/dev/award_drill) and its red
// arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(award_drill, "award_drill", "dev", "off", "off|achievement|advancement|save|busy", "VOTVCOOP_AWARD_DRILL",
    "Drill (the host and client 1; `rig: VERDICT award`): an award pays once per save, and slot 1 reads who earned it. "
    "achievement, advancement -- slot 1 completes an entry, then the host does: one pay. An achievement is one this profile "
    "has completed, left as it was; an advancement one the host has made no progress on. "
    "save -- slot 1 completes it, the host saves its world and drops the record it holds, slot 1 completes it once more: one "
    "pay, read back from the file. busy -- while the record does not answer the host completes one entry and slot 1 another: "
    "each is paid once when it answers. It MUTATES the world, both players' awards and the host's save.")
CFG_FLAG(award_share_off, "award_share_off", "dev", false, "VOTVCOOP_AWARD_SHARE_OFF",
    "Developer red arm (both peers) of the achievement and advancement arms: the lane is off, so a client's award pays its "
    "own screen only (FAIL).")
CFG_FLAG(award_table_off, "award_table_off", "dev", false, "VOTVCOOP_AWARD_TABLE_OFF",
    "Developer red arm (the host) of the advancement arm: a claim is looked up in the host's own lists and not the game's "
    "table, so an advancement the host has made no progress on is refused (FAIL).")
CFG_FLAG(award_record_off, "award_record_off", "dev", false, "VOTVCOOP_AWARD_RECORD_OFF",
    "Developer red arm (the host) of the advancement arm: the record of paid awards is never asked, so an award pays each "
    "player who completes it (FAIL).")
CFG_FLAG(award_save_off, "award_save_off", "dev", false, "VOTVCOOP_AWARD_SAVE_OFF",
    "Developer red arm (the host) of the save arm: the record is not written with the world, so a loaded save pays its "
    "awards again (FAIL).")
CFG_FLAG(award_owed_off, "award_owed_off", "dev", false, "VOTVCOOP_AWARD_OWED_OFF",
    "Developer red arm (the host) of the busy arm: what waited for the record is dropped when it answers, so a claim is "
    "never paid and the host's own award never listed (FAIL).")
