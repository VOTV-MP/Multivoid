// coop/config/config_registry_rows_dev_text_field.inc -- the [dev] rows of the native text box drill and of its red arms
// (coop/dev/text_field_drill.h), moved out of config_registry_rows_dev.inc so that file stays under the size cap. Included by
// config_registry_rows_dev_siblings.inc at its end; the `tab` arm's red row is in config_registry_rows_dev_input_screens_tab.inc.
// The entry forms are config_registry_rows.inc's.

CFG_ENUM(text_field_drill, "text_field_drill", "dev", "off", "off|enter|escape|ok|tab", "VOTVCOOP_TEXT_FIELD_DRILL",
    "Diagnostic drill, solo at the main menu, with drill_cursor on: opens the browser and its Direct connect window, "
    "clicks the address box with a posted pointer, types 127.0.0.1:1 as posted characters and posts one key. 'enter' "
    "says `rig: VERDICT text-field PASS` when the screen's confirm reads the typed address (and starts no connection), "
    "FAIL when the Enter was read and none came. 'escape' says PASS when the box left the keyboard, kept its text and "
    "the window stayed open with nothing confirmed. 'ok' posts a click on the window's OK button instead of a key and "
    "judges the confirm as 'enter' does. 'tab' posts a Tab instead and says PASS when the password box holds the "
    "keyboard and reads back the text typed into it. Writes nothing to the ini.")
CFG_FLAG(input_screens_bind_off, "input_screens_bind_off", "dev", false, "VOTVCOOP_INPUT_SCREENS_BIND_OFF",
    "The text_field_drill's red arm for 'ok': the input windows' Back and OK buttons are built without catching their "
    "clicks, so the posted click on OK confirms nothing and the drill says FAIL.")
CFG_FLAG(text_field_commit_off, "text_field_commit_off", "dev", false, "VOTVCOOP_TEXT_FIELD_COMMIT_OFF",
    "The text_field_drill's red arm: every native text box is built without catching its OnTextCommitted, so Enter and "
    "Escape reach nobody and the drill says FAIL.")
CFG_FLAG(text_field_escape_take_off, "text_field_escape_take_off", "dev", false,
    "VOTVCOOP_TEXT_FIELD_ESCAPE_TAKE_OFF",
    "The text_field_drill's red arm: a focused native text box that takes an Escape press does not record it, so the "
    "screen reads the press's release as its own Escape and closes, and the escape arm says FAIL.")
