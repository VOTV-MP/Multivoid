// coop/config/config_registry_rows_dev_report_window.inc -- the [dev] row of the report window drill
// (coop/dev/report_window_drill.h). Included by config_registry_rows_dev_siblings.inc, so the row keeps its place in every
// expansion of the list. The entry form is config_registry_rows.inc's.

CFG_ENUM(report_window_drill, "report_window_drill", "dev", "off", "off|on|picture|escape_not_taken|aside_answers|enter_kept|enter_always",
    "VOTVCOOP_REPORT_WINDOW_DRILL",
    "Drill (solo, one peer launched to the main menu, with drill_cursor=1) of the Report a bug window: it opens, types into "
    "What happened with posted characters (two lines, then a long one that must wrap in a box 110 high), closes it by two "
    "Escapes and finds the text again, presses Enter with no box (none may pass the window), saves a short text (the form's "
    "sentence, no report) and a full one of two lines (the Report saved dialog, the zip holds both and the break), and "
    "answers Could not connect by Enter, Escape and its "
    "Report a bug button. Says `rig: VERDICT report-window PASS`, FAIL at the first failed check, or INVALID. 'picture' "
    "runs the first two steps, says `rig: SHOT report-window` and holds the window. Developer red arms, never set: "
    "'escape_not_taken' (the first Escape closes the window: FAIL at step 3), 'aside_answers' (Enter presses an Aside "
    "button: FAIL at step 8), 'enter_kept' (the window takes Enter from its boxes: FAIL at step 2), 'enter_always' (the "
    "window lets every Enter through: FAIL at step 5).")
