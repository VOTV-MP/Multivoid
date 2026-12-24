// coop/config/config_registry_rows_dev_backup_skin.inc -- the [dev] rows of the backup skin's drill and its red arms
// (coop/dev/backup_skin_drill, coop/dev/backup_skin_red), included by config_registry_rows_dev_siblings.inc at its end.
// The entry forms are config_registry_rows.inc's.

CFG_ENUM(backup_skin_drill, "backup_skin_drill", "dev", "off", "off|on|observer|alone|stage", "VOTVCOOP_BACKUP_SKIN_DRILL",
    "[dev] The drill of the backup skin, read by coop/dev/backup_skin_drill. It writes player_skin (backup_skin_drill_pak) "
    "and player_backup_skin before they are read at boot and puts them back. on (BOTH peers, each with a pak the other "
    "lacks, VOTVCOOP_CAN_DIR, one rejoin of the guest), observer (three peers, the third reads the second's record) and "
    "alone (one host with no guest) end with `rig: VERDICT backup_skin PASS|FAIL|INVALID`, the third peer with "
    "`backup_skin_observer`. stage only writes the two keys, for a picture another drill takes; the next start puts "
    "them back. Honoured only in a process the test rig started.")
CFG_ENUM(backup_skin_drill_red, "backup_skin_drill_red", "dev", "none", "none|nobackup|noconverge|oldwalk",
    "VOTVCOOP_BACKUP_SKIN_DRILL_RED",
    "[dev] The red arms of backup_skin_drill, honoured only in a process the test rig started: nobackup (another player's "
    "body ignores the backup), noconverge (no pak name is ever asked, so no body and no page learns it is not here), "
    "oldwalk (the roster row's mute bit is looked for behind the record as behind a name).")
CFG_STRING(backup_skin_drill_pak, "backup_skin_drill_pak", "dev", "", "VOTVCOOP_BACKUP_SKIN_DRILL_PAK", false,
    "[dev] The pak skin this machine's player wears in backup_skin_drill: its name, the pak installed on this machine "
    "alone.")
CFG_STRING(backup_skin_drill_saved, "backup_skin_drill_saved", "dev", "", nullptr, false,
    "[dev] Written by backup_skin_drill: the run and the player_skin and player_backup_skin it found, put back by the "
    "drill or at the next start of another run.")
