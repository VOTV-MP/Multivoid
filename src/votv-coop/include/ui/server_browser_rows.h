// ui/server_browser_rows.h -- THE SERVER LIST'S MODEL: the lobbies the master listed, the order they are shown in, what the
// search and the include boxes leave out, the sort, and which one is picked. No widget lives here: the table
// (ui/server_browser_table) paints what this module says, and the window around it (ui/server_browser_native) drives both.
// Game thread only.
//
// THE INVARIANT THIS MODULE EXISTS TO HOLD: a row's identity is its `lobbyId`, never its index. The master emits lobbies in
// arbitrary order and the client imposes a total order at the parse site (`lobby_client.cpp`: proof, name, id), which makes it
// stable for a GIVEN SET and nothing more. One host leaving while another joins gives the same count with different members,
// so an index cannot identify a row across a refresh; the pick is a lobby id.
//
// THE ORDER MOVES ONLY ON THE PLAYER'S OWN ACTION. A header click sorts by that column and Refresh sorts again; an automatic
// fetch updates the rows in place, appends a lobby that is new at the END of the order and drops one that left, and moves
// nothing else (MTA keeps a list's order under the reader's hand the same way, CServerBrowser.cpp's sort is re-run by the
// header click and by a refresh). Search, the include boxes and the sort run on the whole list first, so the rows shown are
// the best kMaxRows of it, not the first.

#pragma once

#include "coop/net/lobby_client.h"   // LobbyRow
#include "coop/net/lobby_find.h"     // the find's result and states

#include <cstdint>
#include <string>

namespace ui::server_browser_rows {

// How many rows the table shows at most; past it the status asks the player to refine the search. The table's widgets are a
// window over these rows, so their paint does not grow with this number.
constexpr int kMaxRows = 64;

// What the list is sorted by. List is the client's own order (proof, name, id), which a Refresh returns to.
enum class SortKey { List, Server, Players };
struct Sort {
    SortKey key        = SortKey::List;
    bool    descending = false;
};

// ---- the list ------------------------------------------------------------------------

// Pulls the fetched list and rebuilds the view. `resort` is the player's own action (Refresh, a header click); without it the
// order the player sees is kept. Called when a fetch arrives and after every player action that changes what is shown.
void Update(bool resort);

// The fetch generation `Update` last PAINTED. The screen compares it against `session_manager::RowsGeneration()` so a lobby
// that arrives between two timed fetches is drawn on arrival rather than at the next tick of the 5 s cadence.
uint64_t PaintedGeneration();

// A counter that moves whenever the rows shown, their order or their content changed: what the table repaints on.
uint64_t ViewStamp();

// HOW MANY SERVERS THE MASTER LISTED, and HOW LONG AGO WE HEARD IT (ms; 0 = never). The DATA count, not the rows on screen.
int      Count();
uint64_t MsSinceFetch();

// A ROW'S AGE AS OF NOW: the master's seconds-since-heartbeat plus however long we have been holding the list.
int AgeNowSec(const coop::net::lobby::LobbyRow& r);

// ---- what is shown ---------------------------------------------------------------------

// The rows the table shows, in order: at most kMaxRows. `ShownAt(i)` is valid for 0 <= i < ShownRows().
int                              ShownRows();
const coop::net::lobby::LobbyRow& ShownAt(int i);
const char*                      RowId(int i);

// How many lobbies survive the search and the include boxes (before the kMaxRows cut), and how many the include boxes alone
// left out. Matching() > ShownRows() says the cut fired.
int Matching();
int HiddenRows();

// ---- the player's choices ----------------------------------------------------------------

// The search text, as typed (UTF-8): server names are matched composed and case-folded, anywhere in the name. Empty shows every server.
void               SetSearch(const std::string& utf8);
const std::string& Search();

// The menu was rebuilt: its search box is new and empty, so the search the old box held goes with it, and the player-name
// find with it. Game thread.
void               Forget();

// The master's answer to the player's Enter in the search box (coop/net/lobby_find): the lobbies whose players match join the
// ones whose name matches. The caller hands over the held result only while the box still holds the text it was asked for, and
// an empty result otherwise. A lobby id the list does not hold is ignored; the include boxes still narrow what the hits show.
// Rebuilds the view when the result differs from the one held.
void               SetFind(const coop::net::lobby_find::Result& result);
coop::net::lobby_find::State FindState();
bool                         FindMore();   // the master had more hits than the 20 it returned

// A header click: the same column flips its direction, another column starts ascending. Refresh calls Resort.
void       ToggleSort(SortKey key);
void       Resort();
const Sort& CurrentSort();

// ---- the pick ----------------------------------------------------------------------------

// Picks the lobby `id` if it is shown. True when the pick changed.
bool Choose(const std::string& id);

// Moves the pick `delta` rows through the shown rows (Up and Down), starting from the first or the last when nothing is picked.
// True when the pick changed.
bool MovePick(int delta);

// The picked lobby's id, empty when none, and its DATA, false when nothing is picked. Resolved by lobby id against the list
// last fetched. A pick whose lobby has since vanished, or that the search or an include now leaves out, is dropped.
const char* SelectedId();
bool        Selected(coop::net::lobby::LobbyRow& out);

}  // namespace ui::server_browser_rows
