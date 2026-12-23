// ui/bug_report_window.h -- "Report a bug": the window that makes a report file on this PC. What happened, what was
// expected and an optional contact, the files the report will hold with their sizes, and "Save report" (coop/bug_report
// builds the zip; nothing is sent). A saved report closes the window and says so in a dialog with "Show in folder"; a
// form that is refused and a report that failed say their sentence on the window's status line. The three texts are
// kept while the window is closed and put back on the next opening. Opened by Settings > Multiplayer: Help and by the
// "Could not connect" dialog. Game thread.

#pragma once

#include <string>

namespace ui::bug_report_window {

// Once, at boot: the window follows the report's status.
void Install();

// Builds the window and shows it over the menu. `prefill` goes into "What happened" when that text is empty. A no-op
// while it is open.
void Open(const std::string& prefill = {});
// Takes it down, `why` named in the log. A no-op while it is closed.
void Close(const char* why);

// ---- [dev] what a drill of the window reads ----

// The window's parts while it is open. The surface keeps them alive; closing forgets them.
struct Parts {
    void* back = nullptr;      // the Back button
    void* save = nullptr;      // Save report
    void* happened = nullptr;  // the three fields' widgets (ui/native_text_field's Box)
    void* expected = nullptr;
    void* contact = nullptr;
    void* files = nullptr;     // the line of files, empty until the list is read
    void* status = nullptr;    // the status line, collapsed while there is nothing to say
};
// Null while the window is closed.
const Parts* DevParts();

}  // namespace ui::bug_report_window
