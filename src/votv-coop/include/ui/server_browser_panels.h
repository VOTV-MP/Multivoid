// ui/server_browser_panels.h -- THE TEXT BESIDE AND UNDER THE LIST: what the chosen server IS (the details column) and
// what the SCREEN currently knows (the status lines).
//
// WHY THEY EXIST AT ALL. The browser used to be a five-column table with a one-line footer:
// every fact about a server had to fit in a column ~130 px wide, and every fact about the
// screen had to fit in one sentence that the next sentence overwrote. That shape was rejected
// whole, and the redesign's root is VOTV's OWN save browser -- a list, and a second column that
// opens on a picked slot with that slot's facts. This module is that column and the lines under
// the list's button band.
//
// WHY ONE TU FOR BOTH. They are two halves of one idea -- "everything that is not the list" --
// they are built in the same pass, repainted on the same tick, and they share the one mechanism
// that makes repainting them affordable (below). Splitting them would duplicate that mechanism
// into two files whose only difference is which strings they render.

#pragma once

namespace ui::server_browser_panels {

// The details column's width: the list window's size (the pick list's second 600-wide column). The screen reserves it
// beside the window so the pair centres on the screen.
inline constexpr float kDetailsW = 600.f;

// ---- construction -------------------------------------------------------------------

// Build the DETAILS column into `holder`, a UHorizontalBox: a framed box kDetailsW wide and 700 high, always on screen. It
// says "Pick a server to see its details." until a row is picked, then the server's name over its facts, whose scroll box
// takes its bar from `barDonor`. False if a widget could not be spawned -- the caller fails the whole build rather than
// shipping a hole.
bool BuildDetails(void* holder, void* barDonor);

// Build the STATUS lines into `parent`, a UVerticalBox in the band's last cell: small right-aligned text, no frame. False
// if a widget could not be spawned.
bool BuildStatus(void* parent);

// Build the list-area notice into `listOverlay`, the list's overlay: the sentence a chosen
// slot with no master shows over its empty list (the Custom tab with no address). Collapsed
// otherwise; Sync decides. False if the widget could not be spawned.
bool BuildListNotice(void* listOverlay);

// The notice's widget, for the self-check to read; null before BuildListNotice.
void* ListNotice();

// How many fetches in a row must fail before the pane says the list's master cannot be reached:
// two means the last two tries went unanswered. The self-check's verdict on a list that never comes
// is decided on the same count.
inline constexpr int kUnreachableAlarmFailures = 2;

// The menu instance died and took the widgets with it.
void Forget();

// ---- painting -------------------------------------------------------------------------

// Repaint the column and the lines from current state. Safe to call every tick: it is rate-limited
// internally to once a second (the fastest thing on either is a seconds counter), and
// every line writes only on a change. `force` skips the rate limit -- pass it when
// something the player just did must show immediately (a selection, a click's answer).
void Sync(bool force);

// A CLICK'S ANSWER, held against the ordinary status text for a few seconds.
//
// This used to be the browser screen's own `SetNotice` writing over the single footer line.
// The status lines have one of their own for it, so an answer no longer erases the server
// count -- but it still expires, because a sentence about an action the player took ten
// minutes ago is not status.
void SetNotice(const char* utf8);

// A HOVER'S EXPLANATION, shown on the notice line for as long as the pointer is on the control it explains. A fresh
// notice keeps the line (a click's answer is never hidden by a pointer resting on a box) and the hint takes it when the
// notice expires; null drops the hint and the line is as it was.
void SetHint(const char* utf8);

// The hint now shown, empty when none.
const char* Hint();

// The details column's empty-state sentence, Visible while no row is picked and Collapsed while one is, and the picked
// server's name line, Visible while one is; null before BuildDetails and after Forget. The self-check reads both.
void* DetailsEmptyLine();
void* DetailsName();

// The details column's two lines about how a game is reached, their VALUES: "Hosted with" (Open port or Automatic) and
// "Players already in" (the counts). A fact with nothing to say is collapsed but still holds its text (empty), which the
// connection words drill reads. Null before BuildDetails and after Forget.
void* HostedLine();
void* PlayersInLine();

}  // namespace ui::server_browser_panels
