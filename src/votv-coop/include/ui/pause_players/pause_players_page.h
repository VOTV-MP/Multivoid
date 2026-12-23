// ui/pause_players/pause_players_page.h -- the Players page's widget tree: what its build is given, what it hands back, and the
// two calls. The page is assembled from the parts (band, status, details, the card pool, the host's record lists) and sits
// over them; the edges (pause_players.cpp) call it.

#pragma once

#include "ui/pause_players/pause_players_records.h"   // Tab
#include "ue_wrap/engine/widget_click.h"

namespace ui::pause_players::detail {

// What the page's build is given by the edges: the handlers each widget family reports to.
struct PageHandlers {
    ue_wrap::widget_click::Handler back = nullptr;
    ue_wrap::widget_click::Handler rules = nullptr;   // the World rules button
    ue_wrap::widget_click::Handler content = nullptr; // the Custom content button
    void (*cardClicked)(int rank) = nullptr;          // a card was pressed: the rank it showed
    void (*tabChosen)(records::Tab tab) = nullptr;    // a tab of the host's page was pressed
};

// The widgets of a built page, per menu instance.
struct Page {
    void* root = nullptr;           // the UUserWidget the switcher takes
    void* column = nullptr;         // the list panel's vertical box, under the list
    void* listPanel = nullptr;      // the list panel's box
    void* backButton = nullptr;
    void* rulesButton = nullptr;
    void* contentButton = nullptr;  // built shown; the edges collapse it while there is no window to reopen
    void* details = nullptr;        // the details column's box, collapsed until a pick
    void* detailsColumn = nullptr;  // its vertical box
    bool  host = false;             // the host's page: taller, with the tabs
    void* playing = nullptr;        // the host's Playing tab: the box of the cards, the band and the status lines
    void* playingSide = nullptr;    // and the box around its details column
};

// Resolves the donors from the menu's switcher children, builds the page's widget tree and binds its events. `host` picks
// which page: the host's has the tabs and the record lists. False, with an [ERROR] naming what is missing, when a donor is
// absent, a widget did not spawn or a bind was refused; the page is then not built and the press does nothing. Not attached
// to the switcher: the caller does that and reads the page's index.
bool BuildPage(void* menu, void* switcher, bool host, const PageHandlers& handlers, Page& out);

// The page's widgets died with their menu: forgets the pool, the donors and the events.
void ForgetPage(const Page& page);

}  // namespace ui::pause_players::detail
