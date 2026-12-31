// coop/config/config_registry_rows_dev_lightning_verdict.inc -- the drill of the lightning a host owes a player and its red
// (coop/moderation/lightning_verdict). The entry forms are config_registry_rows.inc's.
CFG_ENUM(lightning_verdict_red, "lightning_verdict_red", "dev", "off", "off|roof_off", "VOTVCOOP_LIGHTNING_VERDICT_RED",
    "Developer red arm of the lightning a host owes a player: never set. roof_off (the host): a player under a roof is struck.")
CFG_ENUM(lightning_verdict_drill, "lightning_verdict_drill", "dev", "off", "off|on", "VOTVCOOP_LIGHTNING_VERDICT_DRILL",
    "Drill (BOTH peers, a host and one guest, VOTVCOOP_CAN_DIR absolute; `rig: VERDICT lightning-verdict`): a guest on the host's "
    "list is not struck under a roof, is struck outside, keeps what is left when they go in and when the list is read again, and "
    "gets ten strikes in all, seen on both machines. A press strikes once and hurts them. Each takes a picture of a strike.")
