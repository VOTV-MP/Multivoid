// ui/server_browser_rows.h -- THE SERVER LIST ITSELF: the row widgets, the data behind them,
// the identity pairing between the two, and the hover and selection that read it. The window
// around it -- scrim, frame, title strip, footer and ESC -- stays in
// ui/server_browser_native.cpp, which drives this one. The API says WHAT the screen wants and
// never HOW a row is realised: no signature below takes a child index or a widget count. The
// card's layout is private for the same reason -- it is the row builder's own: a lock square and
// two lines, and no header strip. Game thread only: every function here spawns UObjects
// or calls UFunctions.
//
// THE INVARIANT THIS MODULE EXISTS TO HOLD: a row's identity is its `lobbyId`, never its
// index. The master emits lobbies in arbitrary order and the client imposes a total order at
// the parse site (`lobby_client.cpp`), which makes it stable for a GIVEN SET and nothing more.
// One host leaving while another joins gives the same count with different members and shifts
// every row after it, so an index cannot identify a row across a refresh. A row remembers the
// id it was RENDERED with, captured with its text by the single writer (`Sync`).

#pragma once

#include "coop/net/lobby_client.h"   // LobbyRow -- what Selected() hands back
#include "ue_wrap/engine/widget_click.h"   // Handler -- the row's click catcher

#include <cstdint>
#include <string>

namespace ui::server_browser_rows {

// ---- construction -------------------------------------------------------------------

// Adopt the panel the rows live in, and forget every row identity and every event row of the rows
// that went with the old panel. Call it with the new panel when the screen is built, and with
// `nullptr` when the menu instance dies and the widgets die with it -- both sites want exactly
// this pair of effects. A row is a flat UButton: `onRowClicked` is its click handler, bound as
// each row is built, and null builds rows that catch none (a red arm); a row's hover is always
// caught. The handler asks Choose which row was clicked.
void Attach(void* listPanel, ue_wrap::widget_click::Handler onRowClicked);

// The panel, for the callers that must pass it on (the self-check drives it directly).
void* Panel();

// THE SCREEN IS BEING PRESENTED: forget where the pointer was.
//
// The hover is whatever the rows' last hover event said (nothing paints from it). A screen closed and reopened with a
// still hand raises none, so without this the list comes back highlighting whatever row was
// under the cursor last time, over a list that has since been refetched.
void OnShown();

// ---- the list -----------------------------------------------------------------------

// THE SINGLE WRITER of the rows' text, their tints and their id pairing. Pulls the current
// network list, grows the panel if it is short, collapses the surplus, and repaints.
void Sync();

// The fetch generation `Sync` last PAINTED. The screen compares it against
// `session_manager::RowsGeneration()` so a lobby that arrives between two timed fetches is
// drawn on arrival rather than at the next tick of the 5 s cadence.
uint64_t PaintedGeneration();

// HOW MANY SERVERS THE MASTER LISTED, and HOW LONG AGO WE HEARD IT (ms; 0 = never).
//
// The DATA count, not the number of row widgets: the two differ whenever the list is longer
// than the pool, and the status pane's job is to report the world, not our rendering of it.
int      Count();
uint64_t MsSinceFetch();

// A ROW'S AGE AS OF NOW -- the master's seconds-since-heartbeat plus however long we have
// been holding the list. `ageSec` alone is a snapshot that stops being true on arrival, and
// two readers already needed the corrected value (the row dim and the details panel), which
// is why it is here rather than open-coded at each.
int AgeNowSec(const coop::net::lobby::LobbyRow& r);

// ---- the pointer's events -----------------------------------------------------------

// A row's button was clicked: select the lobby that row shows, and repaint the two rows
// whose selection changed. `widget` is the button the click event names. True if the
// selection changed (a click on the chosen row, or on a button that is no shown row's,
// changes nothing).
bool Choose(void* widget);

// A shown row's button and the lobby id it was rendered with, by row index; null and ""
// for an index that shows no row. For the drill that clicks a row.
void*       Button(int i);
const char* RowId(int i);

// A shown row's open-port mark: the text block of its link cell, null for an index that shows no row. About a dozen
// dispatches per call (the row's children are walked down to the cell), for the drill that reads what a row says.
void*       LinkCell(int i);

// ---- what is hovered / chosen -------------------------------------------------------
//
// Both facts have no observer outside the pixels -- a highlight that never appears looks
// exactly like a cursor that was never there -- so the self-check asserts on them.
int         HoveredRow();
const char* SelectedId();

// How many rows the list shows now. Not the panel's child count, which is a high-water mark: rows
// are grown and collapsed, never removed, so a list that shrank still holds the rows it had.
int         ShownRows();

// How many lobbies the master listed that the checkboxes leave out. 0 with both unchecked.
int         HiddenRows();

// The chosen row's DATA, false when nothing is chosen; a join from it goes through the chosen
// master (coop/net/master_slots). Resolved BY LOBBY ID against the rows last
// rendered (invariant above). A selection whose lobby has since vanished from the list answers
// false and drops the highlight, because the host quit while the screen was open and there is
// nothing left to connect to.
bool Selected(coop::net::lobby::LobbyRow& out);

// ---- diagnostics --------------------------------------------------------------------

// WHY ROW `i` DID NOT HOVER: its parts with their live visibility and rects, the two things that
// decide whether the row's button receives the pointer.
void LogRowHitDiagnostics(int32_t i);

}  // namespace ui::server_browser_rows
