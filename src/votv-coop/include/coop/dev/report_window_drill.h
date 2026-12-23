// coop/dev/report_window_drill.h -- [dev] the proof of the "Report a bug" window (ui/bug_report_window). One peer launched to
// the main menu, row report_window_drill, with drill_cursor on. The drill's thread walks these steps in one launch with
// posted clicks, characters and keys, one log line each:
//   1 open    every part is there, the files line fills.       5 enter    with no box, Enter is not let through.
//   2 type    two lines; a long one wraps, the box stays 110.  6 short    the form's sentence, no report.
//   3 escape  the first leaves the box, the second closes.     7 save     the dialog, the zip holds two lines, OK.
//   4 reopen  the text is there, unchanged.                    8 connect  Could not connect: Enter, Escape, Report a bug.
// `picture` runs steps 1 and 2, says `rig: SHOT report-window` and holds the window for the runner's photograph.
// The line is `rig: VERDICT report-window PASS|FAIL|INVALID`: FAIL at the first failed check, INVALID, naming the step,
// past a bound. A red arm switches one production site off and fails at its own step: escape_not_taken at 3,
// aside_answers at 8, enter_kept at 2, enter_always at 5.

#pragma once

#include <windows.h>

namespace coop::dev::report_window_drill {

// Which production site a red arm switches off.
enum class Fix {
    EscapeTaken,   // Escape asks first whether a box holds the keyboard (ui/bug_report_window)
    AsideUnkeyed,  // no key presses an Aside button (ui/native_dialog)
    EnterPasses,   // the window lets Enter through to its boxes (ui/bug_report_window)
    EnterOnlyToBoxes,   // only while a box of several lines holds the keyboard (ui/bug_report_window)
};

// True when the run's red arm names `fix`. Latched on first call; false in every other arm and with the row off.
bool Disabled(Fix fix);

// The drill's thread, spawned by the harness for a menu launch when the row is not off.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::report_window_drill
