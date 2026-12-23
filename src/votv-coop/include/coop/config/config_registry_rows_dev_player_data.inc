// coop/config/config_registry_rows_dev_player_data.inc -- the [dev] rows of the player data folder
// (coop/player_data/player_data_dir.h), of the key's drill arms (coop/net/identity_key_file.h) and of the
// arms of the move of the players' files (coop/player_data/slot_pass.h).
// Included by config_registry_rows_dev_siblings.inc at its end, so the rows keep their place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_STRING(player_data_dir, "player_data_dir", "dev", "", "VOTVCOOP_PLAYER_DATA_DIR", false,
    "Developer: the folder that holds the player key and the stored inventories, in place of multivoid in the game's "
    "SaveGames. The rig gives each peer its own, so two games on one PC are two players. Empty: SaveGames.")
CFG_ROWFLAGS(player_data_dir, kRowPersonText)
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
