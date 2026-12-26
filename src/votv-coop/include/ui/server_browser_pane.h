// ui/server_browser_pane.h -- THE RIGHT PANE of the server browser: About (the picked server's name, whether it needs a
// password, its day, its version and its description) over two folding sections, Players and More info, of which one is open
// at a time (Players first), each with its own game scroll bar. It shows the picked server's LobbyRow and what the master's
// detail holds for it (lobby_detail: the description and the players, asked for when a row is picked); every line caches what
// it last wrote, so a repaint costs a dispatch only where the text changed. Game thread only.

#pragma once

#include "coop/net/lobby_detail.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>

namespace ui::server_browser_pane {

enum class Section { Players, MoreInfo };

// The pane's width, in 1080p Slate units.
inline constexpr float kWidthPx = 292.f;

// Builds the pane into `parent`, a HorizontalBox, `heightPx` high. `onHeaderClicked` is bound to the two section headers; null
// leaves them deaf (the self-check's red arm). False when a widget did not spawn.
bool Build(void* parent, void* barDonor, float heightPx, ue_wrap::widget_click::Handler onHeaderClicked);

// The menu instance died and took the widgets with it: drops the pointers and the headers' click rows.
void Forget();

// Repaints from the picked row (or the empty state). Cheap: only a change writes.
void Sync();

// The "Listed Ns ago" row counts seconds, so it repaints on the 1 Hz cadence between fetches; only that row writes. Game thread.
void SyncAge();

// A section header's click: that section opens and the other folds. False when `button` is not a header of this pane.
bool OnHeaderClicked(void* button);

// Draws the Players section from a lobby's detail: its rows, or the one line that says why there are none. `lobbyName` is what
// the host's own row reads when the host sent no nick. Sync calls it with what lobby_detail holds for the picked row; the
// self-check hands it a made detail. A row is drawn from a pool of lobby_detail::kMaxPlayers, shown or hidden, never rebuilt.
void ShowPlayers(const coop::net::lobby_detail::Detail& detail, const std::string& lobbyName);

// One pooled player row's widgets, for a self-check or a drill that reads what is drawn: the row's box, the nick, the time
// in game and the host mark. False for an index outside the pool, or before the pane is built.
struct PlayerWidgets {
    void* row  = nullptr;
    void* nick = nullptr;
    void* time = nullptr;
    void* mark = nullptr;
};
bool PlayerAt(int index, PlayerWidgets& out);
void* PlayersNoteLine();   // the one line that stands where the rows are not: loading, gone, hidden names, a failure
void* PlayersFootnote();   // "Names as announced by the host", under the rows

// The open section, and the widgets a self-check or a drill reads or presses (the two headers; the bodies; two lines).
Section Open();
void*   PlayersHeader();
void*   MoreInfoHeader();
void*   PlayersBody();
void*   MoreInfoBody();
void*   ConnectionLine();   // More info's Connection value: the host's Connection type
void*   AlreadyInLine();    // More info's count of the players already in, by link; empty when the host reports none
void*   MultivoidLine();    // More info's Multivoid value: the server's build
void*   BuildNoteLine();    // the line under it that says what "unsigned build" means; collapsed unless it is shown
void*   ProfileLine();      // About's description; with no server picked, where the name, colour and skin are set, or nothing

}  // namespace ui::server_browser_pane
