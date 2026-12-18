// ui/server_browser_table.h -- THE SERVER TABLE of the browser: the header (Server, Players, Version) and the 32 px rows under
// it, painted from the model in ui/server_browser_rows. Every click and hover on it arrives as an engine event
// (ue_wrap/widget_click). The Settings shape's strip is the row: a 2 px divider, a name that turns yellow under the pointer, the
// players green (grey when full) and the version in the value colour (red with a mark when it differs from yours); a picked
// row is dark amber. The Server and Players headers sort, and the arrow that says which way is drawn from tinted rects, since
// font_ui has no arrow glyph. Game thread only.

#pragma once

#include "ue_wrap/engine/widget_click.h"

namespace ui::server_browser_table {

// What a click on a row did.
enum class Click { None, Picked, Double };

// Builds the header and the list into `column`, a VerticalBox: the header strip, then the list in its overlay, `listH` high.
// `donorBtn` styles the header buttons and `barDonor` the list's scrollbar. `onRowClicked` and `onHeaderClicked` are the click
// handlers each row and each sortable header is bound with (null builds them catching none: a red arm); a hover is always
// caught. False if a widget could not be built or a bind was refused.
bool Build(void* column, void* donorBtn, void* barDonor, float listH, ue_wrap::widget_click::Handler onRowClicked,
           ue_wrap::widget_click::Handler onHeaderClicked);

// The widgets died with their menu: their event rows are dropped too.
void Forget();

// The list's overlay, for the sentence a master-less list shows over it; and the scroll box the rows live in. Null before Build.
void* ListOverlay();
void* Panel();

// Paints the rows from the model when it changed since the last paint (or `force`): grows the pool, writes the text and the
// colours that changed, collapses the surplus. The scroll position survives a change in the number of rows.
void Sync(bool force);

// The screen is being presented: forget where the pointer was, and paint.
void OnShown();

// A row's button was clicked: the lobby it shows is picked, and the rows whose look changed repaint. The result says whether the
// pick changed and whether this click is the second of a double click on that row.
Click OnRowClicked(void* button);

// A sortable header's button was clicked: the list sorts by that column and the arrows repaint. False for any other widget.
bool OnHeaderClicked(void* button);

// Repaints the pick: the fill of every shown row, after the pick moved.
void RepaintPick();

// Scrolls the picked row into view.
void ScrollPickIntoView();

// The shown row `i`'s button, null for an index that shows no row; which row the pointer is on, -1 for none; the Server header's
// button, for a drill to press. A row's click and hover events are compared against these, never dereferenced.
void* Button(int i);
int   HoveredRow();
void* ServerHeader();

// The arrow the header shows: 0 none, 1 ascending, 2 descending (what the Server header paints now), for the selftest.
int ServerArrow();

// Why row `i` did not hover: its parts with their live visibility and rects. Diagnostic, dev path only.
void LogRowHitDiagnostics(int i);

}  // namespace ui::server_browser_table
