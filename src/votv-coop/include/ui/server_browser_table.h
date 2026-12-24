// ui/server_browser_table.h -- THE SERVER TABLE of the browser: the header (Server, Players, Version) and the 32 px rows under
// it, painted from the model in ui/server_browser_rows. The rows stand in a windowed list (ui/native_row_list), which carries
// their events, hover, double click and scroll position. The Settings shape's strip is the row: a 2 px divider, a name that
// turns yellow under the pointer, a grey "cheats" before the players while the host's cheats are on, the players green (grey
// when full) and the version in the value colour (red with a mark when it differs from yours); a picked row is dark amber. The Server and Players headers sort, and the arrow that says which way is
// drawn from tinted rects, since font_ui has no arrow glyph. Game thread only.

#pragma once

#include "ui/native_row_list.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>

namespace ui::server_browser_table {

// One row's height, Slate units.
inline constexpr float kRowH = 32.f;

// What a click on a row did.
enum class Click { None, Picked, Double };

// A row was clicked: the rank it showed, and whether this is the second click of a double click on that lobby.
using RowClickHandler = void (*)(int rank, bool doubled);

// Builds the header and the list into `column`, a VerticalBox: the header strip, then the list in its overlay, `listH` high.
// `donorBtn` styles the header buttons and `barDonor` the list's scrollbar. `onRowClicked` hears a row's click and
// `onHeaderClicked` is the click handler each sortable header is bound with (null builds them catching none: a red arm).
// `ignoreScroll` is the scroll red arm's (native_row_list's Spec). False if a widget could not be built or a bind was refused.
bool Build(void* column, void* donorBtn, void* barDonor, float listH, RowClickHandler onRowClicked,
           ue_wrap::widget_click::Handler onHeaderClicked, bool ignoreScroll);

// The widgets died with their menu: their event rows are dropped too.
void Forget();

// The list the rows stand in, a row's rank being its place in the model: a row's button, the row under the pointer, and the
// scroll to a row.
ui::native_row_list::List& RowList();

// The words row `rank` shows as its name, read off its widget; empty outside the window. For the selftest.
std::wstring ShownName(int rank);

// The list's overlay, for the sentence a master-less list shows over it; and the scroll box the rows live in. Null before Build.
void* ListOverlay();
void* Panel();

// Paints the rows from the model when it changed since the last paint (or `force`): the list takes the new count, writes the
// text and the colours that changed, and keeps the scroll position.
void Sync(bool force);

// The screen is being presented: forget where the pointer was, and paint.
void OnShown();

// A row's click, applied: the lobby it shows is picked, and the rows whose look changed repaint. The result says whether the
// pick changed and whether this click is the second of a double click.
Click Pick(int rank, bool doubled);

// A sortable header's button was clicked: the list sorts by that column and the arrows repaint. False for any other widget.
bool OnHeaderClicked(void* button);

// Repaints the pick: the fill of every shown row, after the pick moved.
void RepaintPick();

// Scrolls the picked row into view.
void ScrollPickIntoView();

// The Server header's button, for a drill to press.
void* ServerHeader();

// The Server header's word as a text block, for a drill to read.
void* ServerLabel();

// The arrow the header shows: 0 none, 1 ascending, 2 descending (what the Server header paints now), for the selftest.
int ServerArrow();

// Why row `rank` did not hover: its parts with their live visibility and rects. Diagnostic, dev path only.
void LogRowHitDiagnostics(int rank);

}  // namespace ui::server_browser_table
