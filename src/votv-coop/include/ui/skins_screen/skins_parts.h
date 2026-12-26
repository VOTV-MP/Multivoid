// ui/skins_screen/skins_parts.h -- what the Skins screen's own files say to each other: the sizes, the tiles
// (skins_tiles), the pane at the right (skins_pane) and the press of the menu line (skins_entry). Not for other folders.
// Game thread only.

#pragma once

#include "ui/native_screen.h"
#include "ui/native_screen_footer.h"
#include "ui/skins_screen/skins_dev.h"
#include "ui/skins_screen/skins_view.h"

#include <string>
#include <vector>

namespace ui::skins_screen::detail {

// The server browser's window, and inside it the drawing's proportions scaled by one factor, so that five tiles, the
// list's bar and the pane fill it.
inline constexpr float kWindowW = 900.f;
inline constexpr float kWindowH = 700.f;
inline constexpr float kTitleH = 52.f;     // the title band and the gap under it
inline constexpr float kInsetPx = 8.f;
inline constexpr float kBarPx = 16.f;      // the game's scroll bar
inline constexpr float kBodyGapPx = 8.f;   // between the list and the pane
inline constexpr float kScale = (kWindowW - 2.f * ui::native_screen::kNativeRingPx - 2.f * kInsetPx - kBarPx - kBodyGapPx) /
                                (5.f * 150.f + 4.f * 7.f + 340.f);
inline constexpr float kTileW = 150.f * kScale;
inline constexpr float kTileH = 170.f * kScale;
inline constexpr float kTileGapPx = 7.f * kScale;
inline constexpr float kHeadH = 36.f * kScale;
inline constexpr float kPaneW = 340.f * kScale;
inline constexpr float kFigureW = 320.f * kScale;
inline constexpr float kFigureH = 400.f * kScale;
inline constexpr float kBodyH = kWindowH - 2.f * ui::native_screen::kNativeRingPx - kTitleH - ui::native_screen::kFooterBandH;

// UTF-8 as the engine's text.
std::wstring Wide(const char* utf8);

// Why a file of the folder is refused, in the player's words. UTF-8.
const char* RefusalWords(const ui::skins_view::Tile& tile);

namespace tiles {

// A tile was pressed; `key` is skins_view::KeyOf of its tile.
using ChooseFn = void (*)(const std::string& key);

// The list of rows of tiles into `column`, a VerticalBox kBodyH high. `barDonor` gives the scroll bar, `soundDonor` (a
// game button) the sounds of a tile. False when a widget did not spawn or a bind was refused; Forget then.
bool Build(void* column, void* barDonor, void* soundDonor, ChooseFn choose);
void Forget();
// The view moved or the screen is shown: every row is bound anew.
void Show(const std::vector<ui::skins_view::Row>& rows, const std::string& chosenKey);
// The picked frame moves.
void Choose(const std::string& key);
// The screen is being presented: where the pointer was is forgotten.
void OnShown();
// Pictures that have been taken since go onto their tiles.
void TakePictures();
// [dev] The tile's button, its row brought into view; and what its widgets say.
void* Reveal(const std::string& key);
bool Drawn(const std::string& key, std::wstring& name, bool& worn);

}  // namespace tiles

namespace pane {

struct Context {
    bool mainMenu = false;   // nobody is worn in the main menu: a pick is worn in the game
    bool guest = false;      // in a session, not its host
    bool host = false;       // in a session, its host
    std::string backup;      // the backup skin's label, UTF-8
    bool busy = false;       // an order on the files is running: Wear, Rename and Delete are off
};

struct Handlers {
    void (*wear)() = nullptr;
    void (*rename)() = nullptr;
    void (*save)() = nullptr;     // Save, or Enter in the field
    void (*cancel)() = nullptr;
    void (*remove)() = nullptr;
};

// The pane into `holder`, a SizeBox kPaneW wide. False when a widget did not spawn or a bind was refused; Forget then.
bool Build(void* holder, void* soundDonor, const Handlers& handlers);
void Forget();
// The pane shows `tile` (null: nothing but the answer line).
void Show(const ui::skins_view::Tile* tile, const Context& context);
// The line at the pane's foot, red for a refusal; empty hides it.
void Answer(const std::string& utf8, bool refusal);
// A text field holding `title`, with Save and Cancel, takes the name's place; Show puts the rest around it.
void StartRename(const std::string& title);
void EndRename();
bool Renaming();
std::string RenameText();
// The picture, when it has been taken since.
void TakePicture();
// [dev] The pane's widgets and words.
void* PartNow(dev::Part part);
std::wstring LineNow(dev::Line line);
void TypeRename(const std::string& utf8);

}  // namespace pane

// The menu line (skins_entry). Whether it stands bound in `menu`, the ui_menu_C instance, and putting it there; a press
// calls `pressed` with that menu.
using PressedFn = void (*)(void* menu);
bool EntryPlaced(void* menu);
void PlaceEntry(void* menu, PressedFn pressed);
// The menu line says its word anew.
void RelabelEntry();
// [dev] The menu line's button, null when there is none.
void* EntryButton();

}  // namespace ui::skins_screen::detail
