// coop/config/config_registry_rows_dev_alert.inc -- the [dev] rows of the broken-device alert's drill
// (coop/dev/alert_drill), included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(alert_drill, "alert_drill", "dev", false, "VOTVCOOP_ALERT_DRILL",
    "Drill (the host and two clients; MUTATES the world): slot 1 enters the ROOT console, then the host fits the desk's Server "
    "Alert module and breaks a server. Every peer's terminal must hold the server's alert once, and each says "
    "'rig: VERDICT alert PASS|FAIL|INVALID'.")
CFG_FLAG(alert_terminal_off, "alert_terminal_off", "dev", false, "VOTVCOOP_ALERT_TERMINAL_OFF",
    "Developer red (host): a broken-device alert goes onto the ROOT console alone, so a player whose terminal shows another "
    "console, or none, never reads it (alert_drill).")
