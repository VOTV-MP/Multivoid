// ui/skins_screen/skins_screen.h -- the Skins screen: a page of the menu's switcher, in the main menu and in the pause
// menu, behind a yellow "Skins" line right above Help & Info.
//
// Three tabs. "My skins" lists the skins of skins_view (the registry's and the files of the player's skins folder) as
// tiles, with the chosen one large at the right: Wear, and Rename and Delete for a file of the player's own. "Model
// catalog" lists the online catalog of player models (coop/model_catalog) and downloads one into a skin of the folder.
// "Convert a model" lists the models the player chose and makes skins of them (convert_list, coop/skin_import). Wear
// writes the same value the Settings row writes (coop/player/local_body). Nothing here asks for a session: a host alone,
// a host with guests, a guest and a player in the main menu have the whole screen.
//
// Game thread only.

#pragma once

#include "ui/skins_screen/skins_dev.h"
#include "ui/skins_screen/skins_view.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ui::skins_screen {

// Boot, once, after ui::pause_players::Install: the listeners (the skin library, the body's pick, the window's return to
// the front, the main menu's tick, the pause menu's edges and its tick). The main menu's tick puts the line into that
// menu, tried once a second until it stands; the pause menu's line goes in as it opens.
void Install();

// The screen is up.
bool IsOpen();

// The mod's language changed (coop/language): the menu line says its word anew, and a built page is let go, to be built
// in the new language at the next press.
void OnLanguageChanged();

// [dev] What the drills of the screen (coop/dev/skins_screen_drill, skins_convert_drill) read and press. Game thread only.
namespace dev {

void* PartNow(Part part);                     // the widget, null when there is none
std::wstring LineNow(Line line);              // what a line of a pane or of the footer says, empty while it is not shown
bool RenameShown();                           // the name is a field
std::string RenameTyped();
void TypeRename(const std::string& utf8);     // into the field
const std::vector<ui::skins_view::Row>& Rows();
std::string Chosen();                         // the key of the tile the pane shows
bool Busy();                                  // an order on the files is running
void* TileButton(const std::string& key);     // its row is brought into view first; null when no tile has the key
// What the tile's widgets say; false when the tile is not in the list's window (TileButton first).
bool TileDrawn(const std::string& key, std::wstring& name, bool& worn);
std::optional<int32_t> SwitcherNow();         // the menu's page index, of the menu the page was built in
int32_t PageIndex();                          // the screen's own page in that switcher
bool ConvertShown();                          // the screen is up on the tab "Convert a model"
void* ModelRow(uint32_t id);                  // the model's row, brought into view first; null when there is none
std::wstring ModelRowState(uint32_t id);      // what that row says at its right
uint32_t ModelChosen();                       // the id of the chosen model, 0 for none
void TypeModelName(const std::string& utf8);  // into the chosen model's field

// The tab "Model catalog" (coop/dev/catalog_drill).
bool CatalogUp();                             // the tab is up
void TypeSearch(const std::string& utf8);     // into the search field
std::vector<std::string> CatalogShown();      // the names the list shows, in order
std::string CatalogChosen();                  // the model the pane shows, empty for none
std::wstring CatalogStatus();                 // the line under the search
std::wstring CatalogState();                  // the pane's line of state
void* CatalogTile(const std::string& name);   // its row is brought into view first; null when it is not listed
bool CatalogDrawn(const std::string& name, std::wstring& text, bool& pictured);   // false when not in the window
int CatalogPending();                         // tiles of the window with no picture yet
bool CatalogLargeShown();                     // the pane wears the large picture

}  // namespace dev

}  // namespace ui::skins_screen
