// coop/config/config_registry_rows_dev_lightning.inc -- the drill of /lightning and the host's notice
// (coop/moderation/lightning, host_notice): its row and its reds.
CFG_ENUM(lightning_red, "lightning_red", "dev", "off", "off|once|notice", "VOTVCOOP_LIGHTNING_RED",
    "Developer red arms of /lightning and the host's notice, on the host: never set. once: a run ends after its first "
    "strike. notice: a guest's nests are not counted, so the host is never told.")
CFG_ENUM(lightning_drill, "lightning_drill", "dev", "off", "off|on", "VOTVCOOP_LIGHTNING_DRILL",
    "Drill (BOTH peers, a host and one guest, VOTVCOOP_CAN_DIR absolute): /lightning strikes the guest on both peers, is "
    "refused without its right and with cheats off, and the guest's twentieth bird nest tells the host.")
