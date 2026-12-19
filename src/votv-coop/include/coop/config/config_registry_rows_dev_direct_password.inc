// coop/config/config_registry_rows_dev_direct_password.inc -- the [dev] row of the direct-join password drill
// (coop/dev/direct_password_drill.h). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(direct_password_drill, "direct_password_drill", "dev", "off", "off|missing|wrong",
    "VOTVCOOP_DIRECT_PASSWORD_DRILL",
    "Diagnostic drill, on a client at the main menu, with drill_cursor on, no net.role and the browser not auto-opened, "
    "against a host locked with a password: opens the browser and its Join by address window, clicks the address box with "
    "a posted pointer, types net.peer:net.port as posted characters ('wrong' also Tabs to the password box and types a "
    "password the host does not hold), clicks the window's confirm button and watches the refusal come back. Logs the "
    "end-reason modal, whether a direct-window attempt is in flight and the direct window on every change, and says `rig: VERDICT direct-password "
    "PASS` when the window came back with the reason, FAIL when the host admitted the join, refused for another "
    "reason, or the click started nothing. Writes nothing to the ini.")
CFG_FLAG(password_catcher_off, "password_catcher_off", "dev", false, "VOTVCOOP_PASSWORD_CATCHER_OFF",
    "The direct_password_drill's red arm: the refusal listener of the Join by address window is not registered, so a refused "
    "password reaches the end-reason dialog as it did before the catcher, the window does not reopen, and the drill says FAIL.")
