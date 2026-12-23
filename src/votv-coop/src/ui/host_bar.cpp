// ui/host_bar.cpp -- see ui/host_bar.h.

#include "ui/host_bar.h"

#include "coop/session/host_intent.h"
#include "coop/session/host_state.h"
#include "coop/session/join_progress.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_session_settings.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/level_name.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace ui::host_bar {
namespace {

namespace R   = ue_wrap::reflection;
namespace U   = ue_wrap::umg;
namespace P   = ue_wrap::profile;
namespace NS  = ui::native_screen;
namespace SSS = ue_wrap::save_slots_screen;
namespace WC  = ue_wrap::widget_click;

// The bar's size in the game's units, from the approved mock: as high as the band's buttons (40) with their 8 between rows, so
// the band grows by kShift, and inset like the grid (8 at the sides, 4 at the top, as CanvasPanel_256's slot is).
constexpr float kBarH = 40.f;
constexpr float kGap = 8.f;
constexpr float kShift = kBarH + kGap;
constexpr float kInsetX = 8.f;
constexpr float kInsetTop = 4.f;

// Where the pieces of the screen's layout are, by the designer's names (the screen's widget tree, as the game's widget asset
// and the host-start probe measured it): the buttons' band, the canvas holding the two button columns, and the canvas holding
// the save list.
constexpr const wchar_t* kBandName = L"CanvasPanel_243";
constexpr const wchar_t* kGridName = L"CanvasPanel_256";
constexpr const wchar_t* kListName = L"CanvasPanel_325";

ue_wrap::CachedObjRef g_bar;      // the bar's button
ue_wrap::CachedObjRef g_screen;   // the slot screen it stands in
void* g_menu = nullptr;           // the menu it was built for (compared, never dereferenced)
// The menu a failure was decided for: said once and left, since the same menu's screen will not change and the inject asks
// every second. Slot-checked, so a rebuilt menu at the reused address is a new menu.
ue_wrap::CachedObjRef g_failedFor;

const char* BarWords() { return l10n::T("Host this game (multiplayer)"); }

bool Latch(void* menu) {
    g_failedFor.Set(menu);
    return false;
}

// A canvas slot's offsets (left, top, right, bottom), read from the slot's LayoutData (its first four floats), and the slot.
bool ReadOffsets(void* widget, void*& slot, float (&m)[4]) {
    slot = NS::ReadPtr(widget, static_cast<int32_t>(P::off::UWidget_Slot));
    if (!slot || !R::IsLive(slot)) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(slot), L"LayoutData");
    if (off < 0) return false;
    std::memcpy(m, static_cast<const uint8_t*>(slot) + off, sizeof(m));
    return true;
}

bool WriteOffsets(void* slot, const float (&m)[4]) {
    return U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", m, sizeof(m));
}

// The Start game button's click, caught as the engine completes it. A save must be selected, as for the game's Play: the bar has
// no disabled state to keep current, so the answer is given here.
void OnBarClicked(void* /*button*/, void* /*params*/) {
    if (coop::join_progress::Active() || ui::host_session_settings::IsOpen()) return;
    // A Play that is already under way (an armed intent) is not pressed twice.
    if (coop::host_intent::CurrentState() != coop::host_intent::State::None) {
        coop::host_notice::Say(l10n::T("Already starting..."));
        return;
    }
    void* const screen = SSS::MainMenuScreen();
    if (!screen) return;
    const std::wstring slot = SSS::SelectedSlot(screen);
    if (slot.empty()) {
        UE_LOGI("host_bar: Host this game clicked with no save selected");
        coop::host_notice::Say(l10n::T("Pick a save first"));
        return;
    }
    UE_LOGI("host_bar: Host this game clicked -> opening the session window for '%s'",
            ue_wrap::log::Text(slot).c_str());
    ui::host_session_settings::Open();
}

// The pieces of the screen the bar and its room are made from.
struct Layout {
    void* band = nullptr;   // kBandName: the buttons' band, the bar's parent
    void* grid = nullptr;   // kGridName
    void* list = nullptr;   // kListName
};

// A widget's containing panel: UWidget has no Parent field; the parent is its slot's `UPanelSlot::Parent`.
void* PanelOf(void* widget) {
    void* const slot = NS::ReadPtr(widget, static_cast<int32_t>(P::off::UWidget_Slot));
    if (!slot || !R::IsLive(slot)) return nullptr;
    void* const parent = NS::ReadPtr(slot, static_cast<int32_t>(P::off::UPanelSlot_Parent));
    return parent && R::IsLive(parent) ? parent : nullptr;
}

// `button_play`'s parent chain up to the band, and the band's sibling the save list sits in.
bool FindLayout(void* play, Layout& out) {
    out = Layout{};
    int hops = 0;
    for (void* w = play; w && hops < 12; w = PanelOf(w), ++hops) {
        if (R::NameEquals(R::NameOf(w), kGridName)) out.grid = w;
        if (R::NameEquals(R::NameOf(w), kBandName)) {
            out.band = w;
            break;
        }
    }
    void* const root = out.band ? PanelOf(out.band) : nullptr;
    for (int32_t i = 0, n = root ? U::ChildCount(root) : 0; i < n; ++i) {
        void* const child = U::ChildAt(root, i);
        if (child && R::NameEquals(R::NameOf(child), kListName)) out.list = child;
    }
    return out.band && out.grid && out.list;
}

}  // namespace

bool Placed(void* menu) { return menu && menu == g_menu && g_bar.Alive() && g_screen.Alive(); }

void* Button() { return g_bar.Get(); }

// Relabelled in place: a second bar is never built on a screen whose room is already made.
void OnLanguageChanged() {
    void* const bar = g_bar.Get();
    if (void* const text = bar ? U::ChildAt(bar, 0) : nullptr)
        ue_wrap::engine::SetWidgetText(text, coop::text::FromUtf8Lossy(BarWords()).c_str());
}

void Forget() {
    if (void* const old = g_bar.Get()) WC::UnbindClicked(old);
    g_bar.Reset();
    g_screen.Reset();
    g_failedFor.Reset();
    g_menu = nullptr;
}

bool Install(void* menu) {
    if (!menu) return false;
    if (Placed(menu)) return true;
    if (g_failedFor.Is(menu)) return false;   // decided and said for this menu
    if (ue_wrap::engine::CurrentLevelName() != L"menu") return false;
    void* const screen = NS::DonorField(menu, L"umg_saveSlots");
    void* const play = NS::DonorField(screen, L"button_play");
    if (!screen || !play) return false;   // the menu is not fully built yet
    if (g_screen.Is(screen)) {
        // The room was made in this very screen and its bar is gone: nothing here may make it twice, so it is said and left.
        UE_LOGE("host_bar: the bar of this slot screen is gone and its room is already made -- no second bar");
        return Latch(menu);
    }
    // Nothing is spawned or written until the layout is found and every slot of it read: a screen that is not as measured is
    // left exactly as the game made it.
    Layout lay;
    if (!FindLayout(play, lay)) {
        UE_LOGW("host_bar: the slot screen's layout is not as measured (band=%p grid=%p list=%p) -- no bar", lay.band, lay.grid,
                lay.list);
        return Latch(menu);
    }
    void* bandSlot = nullptr;
    void* gridSlot = nullptr;
    void* listSlot = nullptr;
    float band[4], grid[4], list[4];
    if (!ReadOffsets(lay.band, bandSlot, band) || !ReadOffsets(lay.grid, gridSlot, grid) ||
        !ReadOffsets(lay.list, listSlot, list)) {
        UE_LOGW("host_bar: a canvas slot of the slot screen could not be read -- no bar");
        return Latch(menu);
    }

    // The bar first, in a HorizontalBox the band's canvas slot places (the button kit builds into a box): nothing of the layout
    // is changed until the bar and its click exist. The box is attached to the band last of these, so a failure before that
    // leaves the band as it was, and one after removes the box again.
    void* const row = NS::Spawn(L"HorizontalBox", lay.band);
    void* const bar = row ? NS::BuildButton(row, play, coop::text::FromUtf8Lossy(BarWords()).c_str(), NS::kPickListBtnPx)
                          : nullptr;
    if (!bar) {
        UE_LOGW("host_bar: the bar could not be built");
        return Latch(menu);
    }
    NS::SetHSlot(NS::SlotOf(bar), 1.f, NS::kFill, NS::kFill);
    if (!WC::BindClicked(bar, &OnBarClicked)) {
        UE_LOGE("host_bar: the bar's click could not be bound -- no bar");
        return Latch(menu);
    }
    void* const barSlot = U::AddChild(lay.band, row);
    const float anchors[4] = {0.f, 0.f, 1.f, 0.f};   // across the band's top
    const float place[4] = {kInsetX, kInsetTop, kInsetX, kBarH};   // a point anchor's bottom is the height
    if (!barSlot || !U::CallOneValue(barSlot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors)) ||
        !WriteOffsets(barSlot, place)) {
        UE_LOGE("host_bar: the bar could not be placed in the band (slot=%p)", barSlot);
        WC::UnbindClicked(bar);
        if (barSlot) U::RemoveChild(lay.band, row);
        return Latch(menu);
    }

    // The room: the band grows upward by the bar's height, the grid starts below the bar and the save list ends above it, so
    // the grid and the list keep their size. A write that is refused is said; the others stand.
    band[1] -= kShift;
    band[3] += kShift;
    grid[1] += kShift;
    list[3] += kShift;
    const bool made = WriteOffsets(bandSlot, band) & WriteOffsets(gridSlot, grid) & WriteOffsets(listSlot, list);
    if (!made) UE_LOGE("host_bar: a canvas slot refused SetOffsets -- the slot screen's layout is off by the bar's height");

    g_bar.Set(bar);
    g_screen.Set(screen);
    g_menu = menu;
    UE_LOGI("host_bar: the bar stands in slot screen %p (band top %.0f height %.0f, grid top %.0f, list bottom %.0f)", screen,
            band[1], band[3], grid[1], list[3]);
    return true;
}

}  // namespace ui::host_bar
