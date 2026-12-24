// coop/config/config_registry_rows_dev_player_data.inc -- the [dev] rows of the key's drill arms
// (coop/net/identity_key_file.h), of the arms of the move of the players' files
// (coop/player_data/slot_pass.h) and of the drill of the mod's settings, bans and rights
// (coop/dev/data_drill.h), which are read from the environment alone.
// Included by config_registry_rows_dev_siblings.inc at its end, so the rows keep their place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(keepid_noid, "keepid_noid", "dev", false, "VOTVCOOP_KEEPID_NOID",
    "Developer (a drill arm of the key): this PC's id reads as unreadable, so a sealed key cannot be judged and a new "
    "one is written unsealed. Never set on a player's install.")
CFG_FLAG(keepid_mint_on_locked, "keepid_mint_on_locked", "dev", false, "VOTVCOOP_KEEPID_MINT_ON_LOCKED",
    "Developer (a drill's red arm): a key in the mod's folder that cannot be read counts as none and a new one is "
    "made. Never set on a player's install.")
CFG_ENUM(keepid_die_after, "keepid_die_after", "dev", "off", "off|a|b|c|d", "VOTVCOOP_KEEPID_DIE_AFTER",
    "Developer (a drill arm of the move of the players' files): the game ends itself after this step of a move "
    "onto another drive (a copied, b compared, c renamed into place, d the source set aside); c also ends it after "
    "a plain rename. Never set on a player's install.")
CFG_FLAG(keepid_slot_on_open, "keepid_slot_on_open", "dev", false, "VOTVCOOP_KEEPID_SLOT_ON_OPEN",
    "Developer (a drill's red arm): no stored inventories move at the start, only the hosted save's when it is "
    "hosted. Never set on a player's install.")
CFG_ENUM(data_drill, "data_drill", "dev", "off", "off|later|take|use", "VOTVCOOP_DATA_DRILL",
    "Developer (a drill): presses the dialogs about where settings, bans and rights live and prints what is in "
    "force for made-up players. Read from the environment alone: this line does nothing.")
CFG_FLAG(data_red_no_adopt, "data_red_no_adopt", "dev", false, "VOTVCOOP_DATA_RED_NO_ADOPT",
    "Developer (a drill's red arm): nothing is taken over from the mod's folder. Read from the environment alone: "
    "this line does nothing.")
CFG_FLAG(data_red_no_seal, "data_red_no_seal", "dev", false, "VOTVCOOP_DATA_RED_NO_SEAL",
    "Developer (a drill's red arm): no server folder is judged for where its rights were made. Read from the "
    "environment alone: this line does nothing.")
