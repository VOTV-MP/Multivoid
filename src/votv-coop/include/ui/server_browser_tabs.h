// ui/server_browser_tabs.h -- THE MASTER TABS above the server list: one per master slot
// (coop/net/master_slots.h), the chosen one filled. Picking a tab chooses whose list the browser
// shows and where a game the player hosts is listed, and the choice is remembered in the ini.
//
// MTA's browser keeps one tab per list SOURCE (CServerBrowser.cpp: a tab each for Internet, LAN,
// Favourites and Recent; OnTabChanged saves the options and fetches that source's list on its
// first view, or on every switch with auto-refresh on; the saved tab is restored when the browser
// is created). Divergence: the tabs re-feed the ONE list rather than each owning a list widget,
// because a lobby id is per master and the rows are the same shape on every tab; so a switch
// always fetches, since the rows it showed were the other master's. The skin is the list rows'
// own, the kit's selectable skin (native_screen.h): selection is the FILL, hover the frame and the
// TEXT colour, and a selected tab is never lit by the pointer. Each tab is a flat UButton round its
// frame, whose click and hover events the screen binds (ue_wrap/engine/widget_click). Game thread only.

#pragma once

#include "ue_wrap/engine/widget_click.h"

namespace ui::server_browser_tabs {

// Build the strip into `parent`, the list's column, above the list. False if a widget could not
// be built: the caller fails the screen rather than showing a list with no way to change it.
bool Build(void* parent);

// The menu instance died and took the widgets with it: their event rows are dropped too.
void Forget();

// Repaint every tab (a screen just shown). A hover or a click repaints only the tabs whose look
// changed, by itself.
void Sync();

// Binds every tab's OnHovered and OnUnhovered, which light the tab under the pointer. False when
// there are no tabs or a bind was refused.
bool BindHover();

// Binds every tab's OnClicked to `onClicked`, which hands the button it was raised on to Choose.
bool BindClicked(ue_wrap::widget_click::Handler onClicked);

// The click on `widget`: if it is a tab's button, that master becomes the chosen one and the tab
// repaints. True when the chosen master changed, and the caller then refetches and repaints; false
// for a click on the tab already chosen and for a widget that is no tab's.
bool Choose(void* widget);

// For the self-check and the drill to aim at: how many tabs there are, and tab `i`'s button.
int   Count();
void* Tab(int i);

}  // namespace ui::server_browser_tabs
