// coop/config/config_registry_rows_dev_identity.inc -- the [dev] row of the key's drill arm
// (coop/net/identity_key_file.h).
// Included by config_registry_rows_dev_siblings.inc at its end, so the rows keep their place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(keepid_noid, "keepid_noid", "dev", false, "VOTVCOOP_KEEPID_NOID",
    "Developer (a drill arm of the key): this PC's id reads as unreadable, so a sealed key cannot be judged and a new "
    "one is written unsealed. Never set on a player's install.")
