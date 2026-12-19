// coop/config/config_registry_rows_dev_offline.inc -- the [dev] rows of the offline drill (coop/dev/offline_drill): its switch and
// the host's address it dials. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(offline_drill, "offline_drill", "dev", false, "VOTVCOOP_OFFLINE_DRILL",
    "Drill, a client at the main menu (no net.role, drill_cursor on, the browser not auto-opened) with net.online_services off "
    "and dev.public_master_override at a fixture that counts every request ('rig: VERDICT offline PASS|FAIL|INVALID'). It opens the "
    "browser, clicks the Custom tab and then Public and waits for the off notice, clicks Update list, closes the browser with "
    "Back, queues a join that needs the relay the way a menu join does and waits for the refusal (MV-J34) and for the browser to "
    "open again with the notice, then dials offline_drill_addr and waits for 'rig: READY joined'. FAIL at once when the Public "
    "slot is not off, when a join is refused under another code or starts a session, or when 'online: LEAK' is said. Also arms "
    "the seam that queues the drill's join; with the row off that seam refuses.")
CFG_STRING(offline_drill_addr, "offline_drill_addr", "dev", "", "VOTVCOOP_OFFLINE_DRILL_ADDR", false,
    "The offline drill's last step: the host's address (host:port) the client dials by address. Empty makes the drill INVALID at "
    "that step.")
CFG_ROWFLAGS(offline_drill_addr, kRowAddress)
