// ui/skins_screen/skins_tiles.cpp -- the list at the left of the Skins screen: rows of up to five tiles, a group's
// first row under its heading (ui/native_row_list). A row's one button is flat and does nothing; each tile is a button
// of its own, whose click and hover are its own events. See ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "coop/player/skin_label.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_row_list.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/skin_thumbs.h"
#include "ui/text_columns.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"

#include <cstring>
#include <utility>

namespace ui::skins_screen::detail {

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

static_assert(coop::skin_file::kMaxBytes == 4u << 20);   // the size the text below names

const char* RefusalWords(const ui::skins_view::Tile& tile) {
    using Unread = coop::skin_file::library::Unread;
    if (tile.unread == Unread::TooLarge) return l10n::T("The file is larger than 4 MB.");
    if (tile.unread == Unread::Unreadable) return l10n::T("The file cannot be opened.");
    if (tile.unread == Unread::Empty) return l10n::T("The file is empty or cut short.");
    if (tile.why == coop::skin_file::Refusal::Newer) return l10n::T("Made by a newer version of the mod.");
    return l10n::T("The file is damaged or not allowed.");
}

namespace tiles {
namespace {

namespace V  = ui::skins_view;
namespace LB = coop::skin_file::library;
namespace NS = ui::native_screen;
namespace NL = ui::native_row_list;
namespace ST = ui::skin_thumbs;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;

using ue_wrap::FLinearColor;

constexpr float kEdgePx = 2.f;
constexpr float kStripH = 18.f;
constexpr float kPlateH = 16.f;
constexpr size_t kNameColumns = 13;   // a name of more columns than this is taken not to fit its tile

struct Tile {
    void* box = nullptr;
    void* button = nullptr;
    void* edge = nullptr;
    void* face = nullptr;
    void* picture = nullptr;
    void* checking = nullptr;
    void* reason = nullptr;
    void* strip = nullptr;     // the name's box at a skin's foot
    void* name = nullptr;
    void* plate = nullptr;
    void* plus = nullptr;      // the Add tile's sign, where a figure stands
    void* addName = nullptr;   // ... and its name, which wraps
    bool add = false;
    std::string key;       // skins_view::KeyOf of what it shows
    std::string skin;      // the skin whose picture it asks for, empty for none
    bool shown = false;
    bool hovered = false;
    bool pictured = false;
};

struct Entry {
    void* head = nullptr;
    void* headText = nullptr;
    void* row = nullptr;
    void* note = nullptr;
    Tile tile[V::kTilesPerRow];
    int rank = -1;
};

std::vector<Entry> g_entries;
std::vector<V::Row> g_rows;
std::string g_chosen;
ChooseFn g_choose = nullptr;
void* g_soundDonor = nullptr;

void Vis(void* widget, bool shown) { E::SetWidgetVisibility(widget, shown ? 3 : 1); }   // HitTestInvisible / Collapsed

// A child of an Overlay, placed and padded before the tree is live.
void Layer(void* overlay, void* child, uint8_t h, uint8_t v, float left, float top, float right, float bottom) {
    void* const slot = U::AddChild(overlay, child);
    if (!slot) return;
    U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, h, v);
    NS::SetSlotPadding(slot, P::off::UOverlaySlot_Padding, left, top, right, bottom);
}

void* Image(void* outer, const FLinearColor& tint) {
    void* const image = NS::Spawn(L"Image", outer);
    if (!image) return nullptr;
    U::SetImageTintRaw(image, tint);
    E::SetWidgetVisibility(image, 3);
    return image;
}

void* Label(void* outer, const wchar_t* text, int size, const FLinearColor& colour, uint8_t justify) {
    void* const block = NS::Spawn(L"TextBlock", outer);
    if (!block) return nullptr;
    U::StyleTextBlock(block, size, colour, justify);
    E::SetWidgetText(block, text);
    E::SetWidgetVisibility(block, 3);
    return block;
}

void PaintTile(Tile& t) {
    const bool chosen = !g_chosen.empty() && ::_stricmp(t.key.c_str(), g_chosen.c_str()) == 0;
    NS::ApplySelectableSkin(t.face, t.edge, t.hovered, chosen);
    const FLinearColor colour = NS::PointerLit(t.hovered, chosen) ? NS::Hover() : chosen ? NS::Value() : NS::Text();
    E::SetTextBlockColorDispatch(t.name, colour);
    if (!t.add) return;
    E::SetTextBlockColorDispatch(t.plus, colour);
    E::SetTextBlockColorDispatch(t.addName, colour);
}

Tile* TileAt(void* button) {
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.button == button && t.shown) return &t;
    return nullptr;
}

void OnClicked(void* widget, void*) {
    Tile* const t = TileAt(widget);
    if (!t || !g_choose) return;
    const std::string key = t->key;   // the choice binds the rows anew
    g_choose(key);
}

void OnHovered(void* widget, void*) {
    if (Tile* const t = TileAt(widget)) {
        t->hovered = true;
        PaintTile(*t);
    }
}

void OnUnhovered(void* widget, void*) {
    if (Tile* const t = TileAt(widget)) {
        t->hovered = false;
        PaintTile(*t);
    }
}

bool BuildTile(void* row, Tile& t) {
    t.box = NS::Spawn(L"SizeBox", row);
    t.button = t.box ? NS::Spawn(L"Button", t.box) : nullptr;
    void* const layers = t.button ? NS::Spawn(L"Overlay", t.button) : nullptr;
    if (!layers) return false;
    U::SetSizeBoxWidth(t.box, kTileW);
    U::SetSizeBoxHeight(t.box, kTileH);
    U::CloneButtonStyle(t.button, g_soundDonor);   // the game's sounds; WrapFlat takes its brushes away
    t.edge = Image(layers, NS::Border());
    t.face = Image(layers, NS::RowBg());
    void* const pictureBox = NS::Spawn(L"SizeBox", layers);
    t.picture = pictureBox ? Image(pictureBox, NS::Plain()) : nullptr;
    t.checking = Label(layers, Wide(l10n::T("checking...")).c_str(), 10, NS::Dim(), NS::kJustCenter);
    t.reason = Label(layers, L"", 9, NS::Bad(), NS::kJustCenter);
    t.plus = Label(layers, L"+", 40, NS::Text(), NS::kJustCenter);
    t.addName = Label(layers, Wide(l10n::T("Convert a model")).c_str(), 11, NS::Text(), NS::kJustCenter);
    void* const stripBox = NS::Spawn(L"SizeBox", layers);
    t.strip = stripBox;
    void* const strip = stripBox ? NS::Spawn(L"Overlay", stripBox) : nullptr;
    void* const stripFill = strip ? Image(strip, FLinearColor{0.f, 0.f, 0.f, 0.8f}) : nullptr;
    t.name = strip ? Label(strip, L"", 11, NS::Text(), NS::kJustCenter) : nullptr;
    t.plate = NS::Spawn(L"SizeBox", layers);
    void* const plate = t.plate ? NS::Spawn(L"Overlay", t.plate) : nullptr;
    void* const plateFill = plate ? Image(plate, NS::Srgb(0x2E, 0x7D, 0x32)) : nullptr;
    void* const plateText = plate ? Label(plate, Wide(l10n::T("Worn")).c_str(), 10, NS::Text(), NS::kJustCenter) : nullptr;
    if (!t.edge || !t.face || !t.picture || !t.checking || !t.reason || !t.plus || !t.addName || !stripFill || !t.name ||
        !plateFill || !plateText)
        return false;
    Layer(layers, t.edge, NS::kFill, NS::kFill, 0.f, 0.f, 0.f, 0.f);
    Layer(layers, t.face, NS::kFill, NS::kFill, kEdgePx, kEdgePx, kEdgePx, kEdgePx);
    const float pictureH = kTileH - 2.f * kEdgePx;
    U::SetSizeBoxHeight(pictureBox, pictureH);
    U::SetSizeBoxWidth(pictureBox, pictureH * kFigureW / kFigureH);
    U::SetContent(pictureBox, t.picture);
    Layer(layers, pictureBox, NS::kCenter, NS::kTop, 0.f, kEdgePx, 0.f, 0.f);
    Layer(layers, t.checking, NS::kFill, NS::kCenter, kEdgePx, 0.f, kEdgePx, 0.f);
    U::SetAutoWrapText(t.reason, true);
    Layer(layers, t.reason, NS::kFill, NS::kBottom, kEdgePx + 2.f, 0.f, kEdgePx + 2.f, kStripH + kEdgePx + 2.f);
    Layer(layers, t.plus, NS::kFill, NS::kCenter, kEdgePx, 0.f, kEdgePx, kStripH);
    U::SetAutoWrapText(t.addName, true);
    Layer(layers, t.addName, NS::kFill, NS::kBottom, kEdgePx + 2.f, 0.f, kEdgePx + 2.f, kEdgePx + 4.f);
    U::SetSizeBoxHeight(stripBox, kStripH);
    Layer(strip, stripFill, NS::kFill, NS::kFill, 0.f, 0.f, 0.f, 0.f);
    U::SetClipping(t.name, 1);   // ClipToBounds: a long name is cut at the tile's edge (Fill keeps its start)
    Layer(strip, t.name, NS::kFill, NS::kCenter, 2.f, 0.f, 2.f, 0.f);
    U::SetContent(stripBox, strip);
    Layer(layers, stripBox, NS::kFill, NS::kBottom, kEdgePx, 0.f, kEdgePx, kEdgePx);
    U::SetSizeBoxHeight(t.plate, kPlateH);
    Layer(plate, plateFill, NS::kFill, NS::kFill, 0.f, 0.f, 0.f, 0.f);
    Layer(plate, plateText, NS::kFill, NS::kCenter, 4.f, 0.f, 4.f, 0.f);
    U::SetContent(t.plate, plate);
    Layer(layers, t.plate, NS::kRight, NS::kTop, 0.f, kEdgePx + 3.f, kEdgePx + 3.f, 0.f);
    if (!U::WrapFlat(t.button, layers) || !U::SetContent(t.box, t.button)) return false;
    if (void* const slot = NS::AddHFill(row, t.box, 0.f, NS::kLeft, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kTileGapPx, 0.f);
    return WC::BindClicked(t.button, &OnClicked) && WC::BindDelegate(t.button, L"OnHovered", &OnHovered) &&
           WC::BindDelegate(t.button, L"OnUnhovered", &OnUnhovered);
}

// The picture of a ready skin, when it has been taken: the tile's name stands alone until then.
void Picture(Tile& t) {
    void* const texture = t.skin.empty() ? nullptr : ST::TextureFor(t.skin, ST::Framing::Figure);
    t.pictured = texture != nullptr;
    if (texture) U::SetImageTexture(t.picture, texture);
    Vis(t.picture, t.pictured);
}

void Fill(Tile& t, const V::Tile& from) {
    t.key = V::KeyOf(from);
    t.add = from.kind == V::Kind::Add;
    t.skin = !t.add && from.state == LB::State::Ready ? from.name : std::string();
    t.shown = true;
    E::SetWidgetVisibility(t.box, 4);   // SelfHitTestInvisible: its button takes the pointer
    const std::wstring label = Wide(from.label.c_str());
    E::SetWidgetText(t.name, label.c_str());
    // A long name keeps its start in sight: it stands at the left and is cut at its end, any other stands in the middle.
    E::SetTextBlockJustification(t.name, ui::TextColumns(label) > kNameColumns ? 0 : 1);
    Vis(t.checking, from.state == LB::State::Checking);
    const bool refused = from.state == LB::State::Refused;
    if (refused) E::SetWidgetText(t.reason, Wide(RefusalWords(from)).c_str());
    Vis(t.reason, refused);
    Vis(t.plate, from.worn);
    Vis(t.strip, !t.add);
    Vis(t.plus, t.add);
    Vis(t.addName, t.add);
    Picture(t);
}

class Rows : public NL::Owner {
public:
    int Count() override { return static_cast<int>(g_rows.size()); }

    bool BuildEntry(int entry, void* btn) override {
        if (entry == static_cast<int>(g_entries.size())) g_entries.emplace_back();
        Entry& e = g_entries[static_cast<size_t>(entry)];
        void* const column = NS::Spawn(L"VerticalBox", btn);
        void* const headBox = column ? NS::Spawn(L"SizeBox", column) : nullptr;
        void* const headColumn = headBox ? NS::Spawn(L"VerticalBox", headBox) : nullptr;
        e.headText = headColumn ? Label(headColumn, L"", 16, NS::Accent(), NS::kJustLeft) : nullptr;
        void* const lineBox = headColumn ? NS::Spawn(L"SizeBox", headColumn) : nullptr;
        void* const line = lineBox ? Image(lineBox, NS::Border()) : nullptr;
        e.row = column ? NS::Spawn(L"HorizontalBox", column) : nullptr;
        e.note = column ? Label(column, L"", 11, NS::Dim(), NS::kJustLeft) : nullptr;
        if (!e.headText || !line || !e.row || !e.note) return false;
        e.head = headBox;
        U::SetSizeBoxHeight(headBox, kHeadH);
        U::SetContent(headBox, headColumn);
        NS::AddVFill(headColumn, e.headText, 1.f, NS::kFill, NS::kBottom);
        U::SetSizeBoxHeight(lineBox, 1.f);
        U::SetContent(lineBox, line);
        if (void* const slot = NS::AddVFill(headColumn, lineBox, 0.f, NS::kFill, NS::kBottom))
            NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, 1.f, 0.f, 4.f);
        NS::AddVFill(column, headBox, 0.f, NS::kFill, NS::kTop);
        for (Tile& t : e.tile)
            if (!BuildTile(e.row, t)) return false;
        NS::AddVFill(column, e.row, 0.f, NS::kFill, NS::kTop);
        U::SetAutoWrapText(e.note, true);
        NS::AddVFill(column, e.note, 0.f, NS::kFill, NS::kTop);
        return U::WrapFlat(btn, column);
    }

    void Bind(int entry, int rank) override {
        Entry& e = g_entries[static_cast<size_t>(entry)];
        const V::Row& row = g_rows[static_cast<size_t>(rank)];
        e.rank = rank;
        E::SetWidgetVisibility(e.head, row.head ? 3 : 1);
        if (row.head) E::SetWidgetText(e.headText, Wide(coop::skin_label::HeadingOf(row.group)).c_str());
        std::vector<std::string> wanted;
        for (const V::Tile& t : row.tiles)
            if (t.kind == V::Kind::Skin && t.state == LB::State::Ready && !t.name.empty()) wanted.push_back(t.name);
        ST::Request(wanted, ST::Framing::Figure);
        for (int c = 0; c < V::kTilesPerRow; ++c) {
            Tile& t = e.tile[c];
            if (c < static_cast<int>(row.tiles.size())) {
                Fill(t, row.tiles[static_cast<size_t>(c)]);
                PaintTile(t);
                continue;
            }
            t.shown = t.hovered = t.pictured = false;
            t.skin.clear();
            E::SetWidgetVisibility(t.box, 1);
        }
        if (row.more) E::SetWidgetText(e.note, Wide(l10n::T("Only the first 200 skin files are shown.")).c_str());
        Vis(e.note, row.more);
    }

    void Paint(int, int, bool) override {}   // the row's own button is flat; the tiles paint themselves
    std::string KeyOf(int) override { return {}; }
    bool HasHead(int rank) override {
        const V::Row& row = g_rows[static_cast<size_t>(rank)];
        return row.head || row.more;   // the note under the own group's last row needs the room too
    }
    void OnClick(int, bool) override {}
};

Rows g_owner;
NL::List g_list;

Tile* Find(const std::string& key) {
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.shown && ::_stricmp(t.key.c_str(), key.c_str()) == 0) return &t;
    return nullptr;
}

}  // namespace

bool Build(void* column, void* barDonor, void* soundDonor, ChooseFn choose) {
    Forget();
    g_choose = choose;
    g_soundDonor = soundDonor;
    NL::Spec spec;
    spec.rowH = kTileH + kTileGapPx;
    spec.listH = kBodyH;
    spec.headH = kHeadH;
    spec.owner = &g_owner;
    return g_list.Build(column, barDonor, spec);
}

void Forget() {
    g_list.Forget();
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.button) WC::Unbind(t.button);
    g_entries.clear();
    g_rows.clear();
    g_chosen.clear();
    g_choose = nullptr;
    g_soundDonor = nullptr;
}

void Show(const std::vector<V::Row>& rows, const std::string& chosenKey) {
    g_rows = rows;
    g_chosen = chosenKey;
    g_list.Refresh();
}

void Choose(const std::string& key) {
    g_chosen = key;
    if (!g_list.Built()) return;
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.shown) PaintTile(t);
}

void OnShown() {
    for (Entry& e : g_entries)
        for (Tile& t : e.tile) t.hovered = false;
    g_list.OnShown();
}

void TakePictures() {
    if (!g_list.Built()) return;
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.shown && !t.pictured && !t.skin.empty() && ST::TextureFor(t.skin, ST::Framing::Figure)) Picture(t);
}

void* Reveal(const std::string& key) {
    for (size_t rank = 0; rank < g_rows.size(); ++rank)
        for (const V::Tile& from : g_rows[rank].tiles)
            if (::_stricmp(V::KeyOf(from).c_str(), key.c_str()) == 0) {
                g_list.ScrollToRank(static_cast<int>(rank));
                const Tile* const t = Find(key);
                return t ? t->button : nullptr;
            }
    return nullptr;
}

bool Drawn(const std::string& key, std::wstring& name, bool& worn) {
    const Tile* const t = Find(key);
    if (!t) return false;
    name.clear();
    ui::mod_settings::calls::GetText(t->add ? t->addName : t->name, L"TextBlock", L"GetText", name);
    worn = ue_wrap::umg::WidgetVisibility(t->plate) == std::optional<uint8_t>(3);   // HitTestInvisible: shown
    return true;
}

}  // namespace tiles
}  // namespace ui::skins_screen::detail
