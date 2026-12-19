// ui/server_browser_panels.h -- THE TEXT UNDER THE TABLE: what the SCREEN currently knows (the status cell: how many servers,
// how fresh, a click's answer, an alarm, an update) and the sentence over an empty list. The picked server's facts are the right
// pane's (ui/server_browser_pane).
//
// Both are built in one pass, repainted on the same tick, and share the one mechanism that makes repainting them affordable:
// every line caches what it last wrote, so a repaint costs a dispatch only where the text changed.

#pragma once

#include <string>

namespace ui::server_browser_panels {

// ---- construction -------------------------------------------------------------------

// Build the STATUS cell into `parent`, the footer's status slot (ui/native_screen_footer): small left-aligned text, two lines
// that wrap inside the slot. False if a widget could not be spawned.
bool BuildStatus(void* parent);

// Build the list-area notice into `listOverlay`, the list's overlay: the sentence an empty list shows. Collapsed otherwise;
// Sync decides. False if the widget could not be spawned.
bool BuildListNotice(void* listOverlay);

// The notice's widget, for the self-check to read; null before BuildListNotice.
void* ListNotice();

// The text the status cell's first line last wrote (the count, or "Showing N of M" when the table cut), for the self-check to read.
const std::string& CountLine();

// The status clause for a list the client kept only the first `kept` rows of ("first 512 of the master's list"), shown when the master listed more
// than the client holds, and read by the self-check for the same words.
std::string ClientCutNote(int kept);

// How many fetches in a row must fail before the pane says the list's master cannot be reached: two means the last two tries
// went unanswered. The self-check's verdict on a list that never comes is decided on the same count.
inline constexpr int kUnreachableAlarmFailures = 2;

// The menu instance died and took the widgets with it.
void Forget();

// ---- painting -------------------------------------------------------------------------

// Repaint the lines from current state. Safe to call every tick: it is rate-limited internally to once a second (the fastest
// thing on it is a seconds counter), and every line writes only on a change. `force` skips the rate limit -- pass it when
// something the player just did must show immediately (a selection, a click's answer).
void Sync(bool force);

// A CLICK'S ANSWER, held against the ordinary status text for a few seconds, because a sentence about an action the player took
// ten minutes ago is not status.
void SetNotice(const char* utf8);

// A HOVER'S EXPLANATION, shown on the note line for as long as the pointer is on the control it explains. A fresh notice keeps
// the line (a click's answer is never hidden by a pointer resting on a box) and the hint takes it when the notice expires; null
// drops the hint and the line is as it was.
void SetHint(const char* utf8);


}  // namespace ui::server_browser_panels
