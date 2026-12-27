// ui/skins_screen/skins_parts.h -- what the Skins screen's own files say to each other: the sizes, the three tabs
// (skins_tabs) and the pieces they are built of (skins_pieces), My skins' tiles (skins_tiles) and pane (skins_pane), the
// model catalog's page (catalog_page), tiles (catalog_tiles) and pane (catalog_pane), the converter's page
// (convert_page) and pane (convert_pane), and the press of the menu line (skins_entry). Not for other folders. Game
// thread only.

#pragma once

#include "coop/model_catalog/model_catalog.h"
#include "ui/native_screen.h"
#include "ui/native_screen_footer.h"
#include "ui/skins_screen/convert_list.h"
#include "ui/skins_screen/skins_dev.h"
#include "ui/skins_screen/skins_view.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <memory>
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
inline constexpr float kTabsBandH = 40.f;   // the strip of tabs, 32 high, and the gap under it
inline constexpr float kBodyH =
    kWindowH - 2.f * ui::native_screen::kNativeRingPx - kTitleH - kTabsBandH - ui::native_screen::kFooterBandH;
inline constexpr float kPanePadPx = 3.f;   // inside a pane's frame
inline constexpr float kPaneInnerW = kPaneW - 2.f * (ui::native_screen::kNativeRingPx + kPanePadPx);
inline constexpr float kWearH = 34.f;
inline constexpr float kRowH = 32.f;       // a row of buttons, and a field
inline constexpr float kEdgePx = 2.f;      // a tile's frame

// UTF-8 as the engine's text.
std::wstring Wide(const char* utf8);

// ---- the pieces (skins_pieces) ----

// A band of the window: a SizeBox of `height` (into `outBox`) holding a HorizontalBox, inset from the sides, which is
// returned; `column` is a VerticalBox. Null when a widget did not spawn, as for each builder below.
void* BuildBand(void* column, float height, void** outBox);
// The framed column of a pane into `holder`, a SizeBox.
void* BuildPaneColumn(void* holder);
// One line of text under the last, `top` under it, wrapping at the column's width; Say writes it, and collapses it when
// there is nothing to say.
void* Line(void* column, int size, const ue_wrap::FLinearColor& colour, float top);
void Say(void* line, const char* utf8);
std::wstring Said(void* line);   // what it says, empty while it is collapsed
// The box of a figure's picture, `picture` its image, over a flat face.
void* BuildFigure(void* column, void** picture);
// The box that says Worn where Wear stood.
void* BuildWornBox(void* column);
// A box of class `cls` under the last in `column`, `top` under it, as wide as the column.
void* BuildBox(void* column, const wchar_t* cls, float top);
// A tile's layers: a child of an Overlay placed and padded before the tree is live; a solid rectangle and a line of text
// that take no pointer.
void Layer(void* overlay, void* child, uint8_t h, uint8_t v, float left, float top, float right, float bottom);
void* Image(void* outer, const ue_wrap::FLinearColor& tint);
void* Label(void* outer, const wchar_t* text, int size, const ue_wrap::FLinearColor& colour, uint8_t justify);

// ---- the three tabs (skins_tabs) ----

enum class Tab : uint8_t { Mine, Catalog, Convert };

namespace tabs {

using PickedFn = void (*)(Tab);

// The strip of tabs into `column`, a VerticalBox, and under it the two bodies, each a HorizontalBox kBodyH high.
bool Build(void* column, void* donorBtn, PickedFn picked);
void* Body(Tab tab);
void* Button(Tab tab);
// `tab`'s body is shown, the other takes no room, and the strip marks it.
void Show(Tab tab);

// The footer under the bodies: Back, the line of the tab shown, and its primary button. `clicked` hears the three.
bool BuildFooter(void* column, void* donorBtn, ue_wrap::widget_click::Handler clicked);
// `tab`'s line (UTF-8, empty for none) and primary button; `canConvert` is the converter's button.
void ShowFooter(Tab tab, const char* line, bool canConvert);
void* BackButton();
void* ConvertButton();
std::wstring FooterText();   // what the line says, empty while it says nothing

void Forget();

}  // namespace tabs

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

// The one way any tab wears a skin.
using WearFn = void (*)(const std::string& skin);

// The catalog's list at the left, and its small pictures' textures.
namespace catalog_tiles {

struct Events {
    void (*choose)(const std::string& name) = nullptr;
    void (*bound)() = nullptr;   // a row was bound: a picture of it may be missing
};

// The list of rows of tiles into `column`, a VerticalBox, `listH` high. False when a widget did not spawn or a bind was
// refused; Forget then.
bool Build(void* column, void* barDonor, void* soundDonor, float listH, const Events& events);
void Forget();
// The list shows `shown`, places of `list`'s entries (no list: nothing); `toTop` goes back to its first row.
void Show(std::shared_ptr<const coop::model_catalog::List> list, std::vector<uint32_t> shown, bool toTop);
// The picked frame moves.
void Choose(const std::string& name);
void OnShown();
// The sentence over the list, empty for none.
void Note(const char* utf8);
// The names with no small picture yet: the chosen model's, then those of the rows in the list's window.
void Wanted(const std::string& chosen, std::vector<std::string>& out);
// At most one small picture that has come is made a texture, the chosen model's first; true when one was made.
bool TakePicture(const std::string& chosen);
// The small picture's texture, null while none is held.
void* Texture(const std::string& name);
// The textures are let go; no widget is touched.
void LetGo();

// [dev] The names shown; the tile's button, its row brought into view; what its widgets say and whether it wears its
// picture; and how many tiles of the window wait for one.
std::vector<std::string> Names();
void* Reveal(const std::string& name);
bool Drawn(const std::string& name, std::wstring& text, bool& pictured);
int Pending();

}  // namespace catalog_tiles

// The catalog's chosen model, at the right.
namespace catalog_pane {

struct Handlers {
    void (*download)(bool wear) = nullptr;
    void (*cancel)() = nullptr;
    void (*wear)(const std::string& skin) = nullptr;
};

// The pane into `holder`, a SizeBox kPaneW wide. False when a widget did not spawn or a bind was refused; Forget then.
bool Build(void* holder, void* soundDonor, const Handlers& handlers);
void Forget();
// The pane shows `entry` and its job; with no entry, the line that asks for a choice.
void Show(const coop::model_catalog::Entry* entry, const coop::model_catalog::Job& job);
// The large picture of the model shown is made a texture when it has come; true when it was.
bool TakeLarge();
// Whether nothing more is to be asked for the large picture of `name`: it is held, or it made no texture.
bool LargeSettled(const std::string& name);
// The picture again: the large one, else the small one.
void ShowPicture();
void LetGo();

// [dev] The pane's widgets and its line of state.
void* PartNow(dev::Part part);
std::wstring StateNow();
bool LargeShown();

}  // namespace catalog_pane

namespace catalog_page {

// The tab's head, list, pane and foot into `body`, a HorizontalBox kBodyH high. False when a widget did not spawn or a
// bind was refused; Forget then.
bool Build(void* body, void* barDonor, void* soundDonor, WearFn wear);
void Forget();
// The tab came up; another tab is shown; the screen went down.
void Shown();
void Left();
void Closed();
// A frame of the menu while the tab is up: the wish for pictures when it is due, and at most one texture.
void Frame();
// The catalog's news. A job asked to be worn that has ended is worn while the screen is up, and forgotten otherwise.
void Changed(bool screenUp, bool onTab);
// The body's pick moved.
void Refresh();

// [dev] The drill's widgets and reads of the tab.
void* PartNow(dev::Part part);

}  // namespace catalog_page

namespace convert_pane {

// What a row says of its order: in the list at its right, and in the pane under a model that has no skin.
struct StateWords {
    std::string text;   // UTF-8, empty for a row that waits
    ue_wrap::FLinearColor colour;
};
StateWords StateOf(const ui::convert_list::Row& row);

// The pane into `holder`, a SizeBox kPaneW wide; `wear` takes the made skin. False when a widget did not spawn or a bind
// was refused; Forget then.
bool Build(void* holder, void* soundDonor, WearFn wear);
void Forget();
// The pane shows `row`; null: nothing.
void Show(const ui::convert_list::Row* row);
// The name's field leaves the keyboard.
void Blur();
// The picture, when it has been taken since.
void TakePicture();

// [dev] The drill's reads and its typing.
void* PartNow(dev::Part part);
std::wstring StateNow();   // why the model shown has no skin, empty while nothing is said
void TypeName(const std::string& utf8);

}  // namespace convert_pane

namespace convert_page {

// The tab's list and its pane into `body`, a HorizontalBox kBodyH high. False when a widget did not spawn or a bind was
// refused; Forget then.
bool Build(void* body, void* barDonor, void* soundDonor, WearFn wear);
void Forget();
// convert_list's news: the choice and the footer's line follow it, with a page or with none.
void ListChanged();
// The rows and the pane are written anew; OnShown forgets where the pointer was, as the tab comes up.
void Show();
void OnShown();
void Blur();
// The tab's line of the footer, UTF-8: empty with nothing to say.
std::string FooterLine();

// [dev] The drill's widgets of the tab, and its red that empties the list as the screen is left.
void* PartNow(dev::Part part);
void DevLoseRows();

}  // namespace convert_page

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
