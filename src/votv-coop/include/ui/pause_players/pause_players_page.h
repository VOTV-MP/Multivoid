// ui/pause_players/pause_players_page.h -- the Players page's widget tree: what its build is given, what it hands back, and the
// two calls. The page is assembled from the parts (band, status, details, the card pool) and sits over them; the edges
// (pause_players.cpp) call it.

#pragma once

#include "ue_wrap/engine/widget_click.h"

namespace ui::pause_players::detail {

// What the page's build is given by the edges: the handlers each widget family reports to.
struct PageHandlers {
    ue_wrap::widget_click::Handler back = nullptr;
    ue_wrap::widget_click::Handler rules = nullptr;   // the World rules button
    ue_wrap::widget_click::Handler content = nullptr; // the Custom content button
    ue_wrap::widget_click::Handler cardClicked = nullptr;
    ue_wrap::widget_click::Handler cardHovered = nullptr;
    ue_wrap::widget_click::Handler cardUnhovered = nullptr;
    ue_wrap::widget_click::Handler scrolled = nullptr;
};

// The widgets of a built page, per menu instance.
struct Page {
    void* root = nullptr;           // the UUserWidget the switcher takes
    void* column = nullptr;         // the list panel's vertical box, under the list
    void* backButton = nullptr;
    void* rulesButton = nullptr;
    void* contentButton = nullptr;  // built shown; the edges collapse it while there is no window to reopen
    void* details = nullptr;        // the details column's box, collapsed until a pick
    void* detailsColumn = nullptr;  // its vertical box
};

// Resolves the donors from the menu's switcher children, builds the page's widget tree and binds its events. False, with an
// [ERROR] naming what is missing, when a donor is absent, a widget did not spawn or a bind was refused; the page is then not
// built and the press does nothing. Not attached to the switcher: the caller does that and reads the page's index.
bool BuildPage(void* menu, void* switcher, const PageHandlers& handlers, Page& out);

// The page's widgets died with their menu: forgets the pool, the donors and the events.
void ForgetPage(const Page& page);

}  // namespace ui::pause_players::detail
