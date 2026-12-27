// ui/skins_screen/catalog_tiles.cpp -- the list at the left of the tab "Model catalog": rows of five tiles
// (ui/native_row_list), each a model's picture over its name, and the textures of those pictures, at most kHeldMax, the
// farthest row's let go first. A tile waits for its picture with an empty face; a picture the catalog has not got is said
// so. See ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_row_list.h"
#include "ui/text_columns.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <unordered_set>

namespace ui::skins_screen::detail::catalog_tiles {
namespace {

namespace V  = ui::skins_view;
namespace MC = coop::model_catalog;
namespace NS = ui::native_screen;
namespace NL = ui::native_row_list;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace WC = ue_wrap::widget_click;

constexpr int kPerRow = V::kTilesPerRow;
constexpr float kStripH = 18.f;
constexpr float kPictureAspect = 0.625f;   // of the catalog's pictures, width over height
constexpr size_t kNameColumns = 13;        // a name of more columns than this is taken not to fit its tile
constexpr size_t kHeldMax = 60;

struct Tile {
    void* box = nullptr;
    void* button = nullptr;
    void* edge = nullptr;
    void* face = nullptr;
    void* picture = nullptr;
    void* none = nullptr;    // the words for a picture the catalog has not got
    void* name = nullptr;
    std::string model;
    bool shown = false;
    bool hovered = false;
    bool pictured = false;
    bool missing = false;
};

struct Entry {
    void* row = nullptr;
    Tile tile[kPerRow];
    int rank = -1;
};

// A small picture's texture, with the row it was last bound in and the list it was bound of.
struct Held {
    std::string name;
    ue_wrap::GcPin pin;
    R::SlotId slot;
    int row = 0;
    uint32_t list = 0;
};

std::vector<Entry> g_entries;
std::shared_ptr<const MC::List> g_list;
std::vector<uint32_t> g_shown;
std::vector<Held> g_held;
std::unordered_set<std::string> g_unread;   // the names whose bytes made no texture, said once and not asked again
uint32_t g_listNo = 0;                      // moves when the list shown does
std::string g_chosen;
Events g_events;
void* g_soundDonor = nullptr;
void* g_note = nullptr;

const std::string& NameAt(size_t at) { return (*g_list)[g_shown[at]].name; }

void Vis(void* widget, bool shown) { E::SetWidgetVisibility(widget, shown ? 3 : 1); }   // HitTestInvisible / Collapsed

// ---- the textures --------------------------------------------------------------------------------------------------

Held* FindHeld(const std::string& name) {
    for (Held& h : g_held)
        if (h.name == name) return &h;
    return nullptr;
}

// Lets the farthest row's texture go while more than kHeldMax are held, the chosen model's never.
void Trim(int row) {
    while (g_held.size() > kHeldMax) {
        size_t at = g_held.size();
        int farthest = -1;
        for (size_t i = 0; i < g_held.size(); ++i) {
            const Held& h = g_held[i];
            if (h.name == g_chosen) continue;
            const int distance = h.list != g_listNo ? INT_MAX : std::abs(h.row - row);
            if (distance > farthest) {
                farthest = distance;
                at = i;
            }
        }
        if (at == g_held.size()) return;
        g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(at));
    }
}

// The bytes of `name`'s small picture made a texture and held; the catalog may then drop them.
bool Make(const std::string& name, const std::string& bytes, int row) {
    void* const texture =
        U::CreateTextureFromImageBytes(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    MC::ReleasePicture(name, MC::Size::Small);
    Held held;
    if (!texture || !held.pin.Pin(texture)) {
        UE_LOGW("catalog_tiles: the picture of '%s' did not become a texture", name.c_str());
        g_unread.insert(name);
        return false;
    }
    held.name = name;
    held.slot = R::SlotOf(texture);
    held.row = row;
    held.list = g_listNo;
    g_held.push_back(std::move(held));
    Trim(row);
    return true;
}

// ---- the tiles -----------------------------------------------------------------------------------------------------

void PaintTile(Tile& t) {
    const bool chosen = !g_chosen.empty() && t.model == g_chosen;
    NS::ApplySelectableSkin(t.face, t.edge, t.hovered, chosen);
    E::SetTextBlockColorDispatch(t.name, NS::PointerLit(t.hovered, chosen) ? NS::Hover()
                                         : chosen                          ? NS::Value()
                                                                           : NS::Text());
}

// The picture of a tile, or that there is none, or the empty face while it is waited for.
void Picture(Tile& t) {
    void* const texture = Texture(t.model);
    t.pictured = texture != nullptr;
    if (texture) U::SetImageTexture(t.picture, texture);
    Vis(t.picture, t.pictured);
    Vis(t.none, !t.pictured && t.missing);
}

Tile* TileAt(void* button) {
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.button == button && t.shown) return &t;
    return nullptr;
}

Tile* Find(const std::string& name) {
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.shown && t.model == name) return &t;
    return nullptr;
}

void OnClicked(void* widget, void*) {
    Tile* const t = TileAt(widget);
    if (!t || !g_events.choose) return;
    const std::string name = t->model;
    g_events.choose(name);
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
    t.none = Label(layers, Wide(l10n::T("no picture")).c_str(), 10, NS::Dim(), NS::kJustCenter);
    void* const stripBox = NS::Spawn(L"SizeBox", layers);
    void* const strip = stripBox ? NS::Spawn(L"Overlay", stripBox) : nullptr;
    void* const stripFill = strip ? Image(strip, ue_wrap::FLinearColor{0.f, 0.f, 0.f, 0.8f}) : nullptr;
    t.name = strip ? Label(strip, L"", 11, NS::Text(), NS::kJustCenter) : nullptr;
    if (!t.edge || !t.face || !t.picture || !t.none || !stripFill || !t.name) return false;
    Layer(layers, t.edge, NS::kFill, NS::kFill, 0.f, 0.f, 0.f, 0.f);
    Layer(layers, t.face, NS::kFill, NS::kFill, kEdgePx, kEdgePx, kEdgePx, kEdgePx);
    const float pictureH = kTileH - 2.f * kEdgePx;
    U::SetSizeBoxHeight(pictureBox, pictureH);
    U::SetSizeBoxWidth(pictureBox, pictureH * kPictureAspect);
    U::SetContent(pictureBox, t.picture);
    Layer(layers, pictureBox, NS::kCenter, NS::kTop, 0.f, kEdgePx, 0.f, 0.f);
    U::SetAutoWrapText(t.none, true);
    Layer(layers, t.none, NS::kFill, NS::kCenter, kEdgePx, 0.f, kEdgePx, kStripH);
    U::SetSizeBoxHeight(stripBox, kStripH);
    Layer(strip, stripFill, NS::kFill, NS::kFill, 0.f, 0.f, 0.f, 0.f);
    U::SetClipping(t.name, 1);   // ClipToBounds: a long name is cut at the tile's edge (Fill keeps its start)
    Layer(strip, t.name, NS::kFill, NS::kCenter, 2.f, 0.f, 2.f, 0.f);
    U::SetContent(stripBox, strip);
    Layer(layers, stripBox, NS::kFill, NS::kBottom, kEdgePx, 0.f, kEdgePx, kEdgePx);
    if (!U::WrapFlat(t.button, layers) || !U::SetContent(t.box, t.button)) return false;
    if (void* const slot = NS::AddHFill(row, t.box, 0.f, NS::kLeft, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kTileGapPx, 0.f);
    return WC::BindClicked(t.button, &OnClicked) && WC::BindDelegate(t.button, L"OnHovered", &OnHovered) &&
           WC::BindDelegate(t.button, L"OnUnhovered", &OnUnhovered);
}

void Fill(Tile& t, const std::string& name, int row) {
    t.model = name;
    t.shown = true;
    t.missing = g_unread.count(name) != 0;
    if (!U::WidgetIsHovered(t.button, t.hovered)) t.hovered = false;
    E::SetWidgetVisibility(t.box, 4);   // SelfHitTestInvisible: its button takes the pointer
    const std::wstring label = Wide(name.c_str());
    E::SetWidgetText(t.name, label.c_str());
    // A long name keeps its start in sight: it stands at the left and is cut at its end, any other stands in the middle.
    E::SetTextBlockJustification(t.name, ui::TextColumns(label) > kNameColumns ? 0 : 1);
    if (Held* const held = FindHeld(name)) {
        held->row = row;
        held->list = g_listNo;
    }
    Picture(t);
}

class Rows : public NL::Owner {
public:
    int Count() override { return static_cast<int>((g_shown.size() + kPerRow - 1) / kPerRow); }

    bool BuildEntry(int entry, void* btn) override {
        if (entry == static_cast<int>(g_entries.size())) g_entries.emplace_back();
        Entry& e = g_entries[static_cast<size_t>(entry)];
        e.row = NS::Spawn(L"HorizontalBox", btn);
        if (!e.row) return false;
        for (Tile& t : e.tile)
            if (!BuildTile(e.row, t)) return false;
        return U::WrapFlat(btn, e.row);
    }

    void Bind(int entry, int rank) override {
        Entry& e = g_entries[static_cast<size_t>(entry)];
        e.rank = rank;
        for (int c = 0; c < kPerRow; ++c) {
            Tile& t = e.tile[c];
            const size_t at = static_cast<size_t>(rank) * kPerRow + static_cast<size_t>(c);
            if (g_list && at < g_shown.size()) {
                Fill(t, NameAt(at), rank);
                PaintTile(t);
                continue;
            }
            t.shown = t.hovered = t.pictured = t.missing = false;
            t.model.clear();
            E::SetWidgetVisibility(t.box, 1);
        }
        if (g_events.bound) g_events.bound();
    }

    void Paint(int, int, bool) override {}   // the row's own button is flat; the tiles paint themselves
    std::string KeyOf(int) override { return {}; }
    void OnClick(int, bool) override {}
};

Rows g_owner;
NL::List g_view;

}  // namespace

bool Build(void* column, void* barDonor, void* soundDonor, float listH, const Events& events) {
    Forget();
    g_events = events;
    g_soundDonor = soundDonor;
    NL::Spec spec;
    spec.rowH = kTileH + kTileGapPx;
    spec.listH = listH;
    spec.owner = &g_owner;
    if (!g_view.Build(column, barDonor, spec)) return false;
    g_note = NS::AddText(g_view.Overlay(), L"", 12, NS::Dim(), NS::kJustCenter, 0.f);
    if (!g_note) return false;
    U::SetAutoWrapText(g_note, true);
    U::SetSlotAlign(NS::SlotOf(g_note), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(g_note), P::off::UOverlaySlot_Padding, kInsetPx, 0.f, 3.f * kInsetPx, 0.f);
    Say(g_note, "");
    return true;
}

void Forget() {
    g_view.Forget();
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.button) WC::Unbind(t.button);
    g_entries.clear();
    g_list.reset();
    g_shown.clear();
    g_chosen.clear();
    g_events = {};
    g_soundDonor = g_note = nullptr;
    LetGo();
}

void Show(std::shared_ptr<const MC::List> list, std::vector<uint32_t> shown, bool toTop) {
    g_list = std::move(list);
    g_shown = std::move(shown);
    ++g_listNo;
    if (!g_view.Built()) return;
    // A row past the new end is folded away unbound: its tiles show nothing and wish for no picture.
    for (Entry& e : g_entries)
        for (Tile& t : e.tile) {
            t.shown = t.hovered = t.pictured = t.missing = false;
            t.model.clear();
        }
    g_view.Refresh();
    if (toTop) g_view.ScrollToRank(0);
}

void Choose(const std::string& name) {
    g_chosen = name;
    if (!g_view.Built()) return;
    for (Entry& e : g_entries)
        for (Tile& t : e.tile)
            if (t.shown) PaintTile(t);
}

void OnShown() {
    for (Entry& e : g_entries)
        for (Tile& t : e.tile) t.hovered = false;
    g_view.OnShown();
}

void Note(const char* utf8) {
    if (g_note) Say(g_note, utf8);
}

void Wanted(const std::string& chosen, std::vector<std::string>& out) {
    if (!chosen.empty() && !Texture(chosen) && !g_unread.count(chosen)) out.push_back(chosen);
    std::vector<const Entry*> rows;
    for (const Entry& e : g_entries) rows.push_back(&e);
    std::sort(rows.begin(), rows.end(), [](const Entry* a, const Entry* b) { return a->rank < b->rank; });
    for (const Entry* e : rows)
        for (const Tile& t : e->tile)
            if (t.shown && !t.pictured && !t.missing && t.model != chosen) out.push_back(t.model);
}

bool TakePicture(const std::string& chosen) {
    std::shared_ptr<const std::string> bytes;
    if (!chosen.empty() && !Texture(chosen) && !g_unread.count(chosen) &&
        MC::PictureOf(chosen, MC::Size::Small, bytes) == MC::Picture::There && bytes) {
        Tile* const t = Find(chosen);
        const bool made = Make(chosen, *bytes, g_view.FirstRank());
        if (t) {
            t->missing = !made;
            Picture(*t);
        }
        return true;
    }
    for (Entry& e : g_entries)
        for (Tile& t : e.tile) {
            if (!t.shown || t.pictured || t.missing) continue;
            const MC::Picture state = MC::PictureOf(t.model, MC::Size::Small, bytes);
            if (state == MC::Picture::Waiting) continue;
            const bool made = state == MC::Picture::There && bytes && Make(t.model, *bytes, e.rank);
            t.missing = !made;
            Picture(t);
            if (state == MC::Picture::There) return true;
        }
    return false;
}

void* Texture(const std::string& name) {
    for (size_t i = 0; i < g_held.size(); ++i) {
        const Held& h = g_held[i];
        if (h.name != name) continue;
        if (h.pin.Held() && R::IsLiveAt(h.pin.Raw(), h.slot)) return h.pin.Raw();
        g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        break;
    }
    return nullptr;
}

void LetGo() { g_held.clear(); }

// ---- [dev] the drill's ---------------------------------------------------------------------------------------------

std::vector<std::string> Names() {
    std::vector<std::string> names;
    for (size_t at = 0; g_list && at < g_shown.size(); ++at) names.push_back(NameAt(at));
    return names;
}

void* Reveal(const std::string& name) {
    for (size_t at = 0; g_list && at < g_shown.size(); ++at)
        if (NameAt(at) == name) {
            g_view.ScrollToRank(static_cast<int>(at / kPerRow));
            const Tile* const t = Find(name);
            return t ? t->button : nullptr;
        }
    return nullptr;
}

bool Drawn(const std::string& name, std::wstring& text, bool& pictured) {
    const Tile* const t = Find(name);
    if (!t) return false;
    text.clear();
    ui::mod_settings::calls::GetText(t->name, L"TextBlock", L"GetText", text);
    pictured = t->pictured;
    return true;
}

int Pending() {
    int n = 0;
    for (const Entry& e : g_entries)
        for (const Tile& t : e.tile)
            if (t.shown && !t.pictured && !t.missing) ++n;
    return n;
}

}  // namespace ui::skins_screen::detail::catalog_tiles
