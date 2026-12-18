// coop/config/config_registry_rows_dev_multiplayer_click.inc -- the [dev] rows of the MULTIPLAYER button's click drill and
// of its red arms (coop/dev/multiplayer_click_drill.h), moved out of config_registry_rows_dev.inc so that file stays under the
// size cap. Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(multiplayer_click_drill, "multiplayer_click_drill", "dev", "off", "off|open|actions",
    "VOTVCOOP_MULTIPLAYER_CLICK_DRILL",
    "Diagnostic drill, solo at the main menu, with drill_cursor on: walks a posted pointer onto "
    "the MULTIPLAYER button, presses and releases it. 'open' says `rig: VERDICT multiplayer-click PASS` when the "
    "server browser opens on the button's own click, FAIL when it stays closed once the click has been handled. "
    "'actions' goes on from the open browser: it clicks Update list (PASS step: the list's refresh request is "
    "issued) and then Back (PASS: the browser closes), and says FAIL the moment a click has been handled and its "
    "effect is missing.")
CFG_FLAG(browser_actions_bind_off, "browser_actions_bind_off", "dev", false, "VOTVCOOP_BROWSER_ACTIONS_BIND_OFF",
    "The multiplayer_click_drill's red arm for 'actions': the server browser's Back and its action bar (Connect, "
    "Host, Update list, Direct connect, Change name) are built without catching their clicks, so the posted click "
    "on Update list asks for no refresh and the drill says FAIL.")
CFG_FLAG(multiplayer_click_bind_off, "multiplayer_click_bind_off", "dev", false,
    "VOTVCOOP_MULTIPLAYER_CLICK_BIND_OFF",
    "The multiplayer_click_drill's red arm: the MULTIPLAYER button is injected without binding "
    "its click, so the posted click opens nothing and the drill says FAIL.")
