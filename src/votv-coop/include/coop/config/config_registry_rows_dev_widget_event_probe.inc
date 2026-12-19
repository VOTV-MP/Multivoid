// coop/config/config_registry_rows_dev_widget_event_probe.inc -- the [dev] row of the widget event probe
// (coop/dev/widget_event_probe.h). Included by config_registry_rows_dev_siblings.inc at its end, as
// _dev_mod_settings_profile.inc is, so the row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(widget_event_probe, "widget_event_probe", "dev", "off", "off|on|red", "VOTVCOOP_DEV_WIDGET_EVENT_PROBE",
    "Measure probe (one peer at the main menu, drill_cursor on), and it WRITES (a page of widgets added to the menu's "
    "switcher, taken away after). on: builds a page with one slider and one scroll box of 30 rows, binds the slider's "
    "OnValueChanged and the scroll box's OnUserScrolled through widget_click, drags the slider and turns the mouse wheel "
    "over the box by posted messages, then calls USlider::SetValue and UScrollBox::SetScrollOffset from our code, and logs "
    "each count and whether our own calls broadcast. Ends on 'rig: VERDICT widget-event': PASS when the drag and the wheel "
    "each reached their handler, FAIL when a bind was refused or an input that moved its widget never reached the handler, "
    "INVALID when an input had no effect. red: the same run with the slider's expected signature layout made wrong, so "
    "the bind must be refused and the verdict must be FAIL.")
