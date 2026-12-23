// ui/host_tools/host_tools_items.h -- the window's Items tab, for the host and for a guest with the cheats right: a searched,
// windowed list of the game's prop names; the picked one's name and the game's own picture, how many, where (in front of
// this player or at another one) and Spawn, which a double click on a row does too; and the switch for the game's
// Sandbox menu where the mode gives none. The request goes through coop::cheats and the host judges it. Game thread only.

#pragma once

#include <string>

namespace ui::native_row_list { class List; }

namespace ui::host_tools {

class Tab;
Tab& ItemsTab();

namespace items {

// Once, from the window's Install: the catalogue's publication and the players' coming, going and renaming.
void Install();

// [dev] For the drill, while the tab is built: whether the game's list has been read, the rows shown after the search, a
// shown row's name and the rank of a name (-1 when it is not shown), the list, the boxes and buttons, what the Count box
// holds and reads, the picked name, the picture's image widget, and whether it shows a texture.
bool DevListed();
int DevCount();
std::string DevNameAt(int rank);
int DevRankOf(const std::string& name);
ui::native_row_list::List* DevList();
void* DevSearchBox();
void* DevCountBox();
int DevCountValue();
std::string DevCountText();
void* DevSpawnButton();
std::string DevSelected();
void* DevPicture();
bool DevPictureShown();
// Whether each box holds the keyboard; the "Spawn at" button and the player it names (coop::net::kCheatInFront for none);
// the Sandbox row's square and what it shows, -1 while the row is not offered.
bool DevSearchFocused();
bool DevCountFocused();
void* DevTargetButton();
int DevTargetSlot();
void* DevMenuCheck();
int DevMenuPainted();

}  // namespace items
}  // namespace ui::host_tools
