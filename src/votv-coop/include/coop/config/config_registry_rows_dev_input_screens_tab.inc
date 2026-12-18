// coop/config/config_registry_rows_dev_input_screens_tab.inc -- the [dev] red row of the text-field drill's `tab` arm
// (coop/dev/text_field_drill.h; the drill's own enum row sits in config_registry_rows_dev_text_field.inc). Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(input_screens_tab_off, "input_screens_tab_off", "dev", false, "VOTVCOOP_INPUT_SCREENS_TAB_OFF",
    "The text_field_drill's red arm for 'tab': the Direct connect window takes the release of a Tab press but does not "
    "move the keyboard to the other box, so the password box never holds it and the drill says FAIL once the Tab has been "
    "read.")
