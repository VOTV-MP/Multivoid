// coop/config/config_registry_rows_dev_turn_on.inc -- the [dev] rows of the turn-on drill (coop/dev/turn_on_drill): its switch and
// its red arm. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The
// entry forms are config_registry_rows.inc's.

CFG_FLAG(turn_on_drill, "turn_on_drill", "dev", false, "VOTVCOOP_TURN_ON_DRILL",
    "Drill, a client at the main menu (no net.role, drill_cursor on, the browser not auto-opened) "
    "('rig: VERDICT turn-on PASS|FAIL|INVALID'). It sets net.online_services off, opens the browser and presses its Turn on with "
    "posted window messages: the settings file must then say on, the browser must have asked the server list and the button must "
    "be gone. It sets the row off again, opens the Join by code window and presses its Turn on: the file must say on and the code "
    "boxes must be shown in the same window. Last it opens the Host this game window: its line must say services are off; after the "
    "press its line and button must follow and a host must no longer be refused, and its status box must hold its longest texts in "
    "English and Russian, the amber lines at their longest; a picture of each, then one of the server list with its line about "
    "the profile. That line must be due, so run with net.nick PlayerNickname and no chosen colour or skin, else INVALID. The "
    "file's own net.online_services and ui.language lines are put back before the verdict. No answer from a master is needed.")
CFG_FLAG(turn_on_drill_held, "turn_on_drill_held", "dev", false, "VOTVCOOP_TURN_ON_DRILL_HELD",
    "With turn_on_drill: each press's write is answered as held for the run and not saved (the file is written all the same), so "
    "the Host window leg also demands that its line still ends with what the press said after the switch's change has repainted "
    "it.")
CFG_ENUM(turn_on_red, "turn_on_red", "dev", "off", "off|no_write|fixed_status|note_lost", "VOTVCOOP_TURN_ON_RED",
    "Developer red arm of the turn-on drill; never set. no_write -- the press does everything but the write of net.online_services, "
    "so the drill must FAIL where it reads the settings file. fixed_status -- the Host window's status box is held at one height, "
    "so the drill must FAIL where a long text runs out of it. note_lost (with turn_on_drill_held) -- the Host window keeps "
    "nothing of what the press said, so the drill must FAIL at the line the change repainted.")
