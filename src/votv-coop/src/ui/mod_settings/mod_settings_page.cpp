// ui/mod_settings/mod_settings_page.cpp -- our page of Settings: a scroll box of our own beside the game's list, in the same
// window, and the button in the screen's button row that swaps the two. The game's list is never touched but shown or hidden,
// so its search, Hide all and own rows stay as they are, and each list keeps its own scroll place. See
// ui/mod_settings/mod_settings.h.

#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"

#include "mod_settings_detail.h"
#include "mod_settings_page.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"

#include <cstdint>
#include <cstring>
#include <optional>

namespace ui::mod_settings {
namespace detail::page {
namespace {

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;

constexpr uint8_t kCollapsed = 1;   // ESlateVisibility
// Our button's width against one of the game's three: "Game settings" in the longest catalogue needs more than one third.
constexpr float kButtonWidth = 1.6f;

bool g_stays = false;   // the dev red arm: a press of the button changes nothing
void (*g_shown)() = nullptr;   // the builder's, run each time our page comes up

// FSlateChildSize.
struct ChildSize {
    float   value = 1.f;
    uint8_t rule = 0;
    uint8_t pad[3] = {};
};
static_assert(sizeof(ChildSize) == 8);

// A one-byte property (a flag or a byte enum) copied at its own offset.
bool CopyByte(void* dst, void* src, const wchar_t* prop) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(dst), prop);
    return off >= 0 && R::FindPropertyOffset(R::ClassOf(src), prop) == off &&
           U::CloneStyle(dst, static_cast<size_t>(off), src, static_cast<size_t>(off), 1, nullptr, 0);
}

// The place of the game's list, for ours: its canvas layout and z-order, through the slot's own setters (the slot is live).
bool CopyPlace(void* slot, void* donor) {
    void* const cls = R::ClassOf(slot);
    const int32_t layout = R::FindPropertyOffset(cls, L"LayoutData");
    void* const type = R::PropertyInnerStruct(cls, L"LayoutData");
    const int32_t z = R::FindPropertyOffset(cls, L"ZOrder");
    return layout >= 0 && type && z >= 0 && R::ClassOf(donor) == cls &&
           U::CallOneValue(slot, L"CanvasPanelSlot", L"SetLayout", static_cast<uint8_t*>(donor) + layout,
                           R::StructSize(type)) &&
           U::CallOneValue(slot, L"CanvasPanelSlot", L"SetZOrder", static_cast<uint8_t*>(donor) + z, sizeof(int32_t));
}

// Our button and its word, dressed as the Binds button and its word. Before either is in the tree, so the writes are raw.
bool Dress(void* button, void* label, void* donor, void* donorLabel) {
    U::CloneButtonStyle(button, donor);
    if (!CloneProp(button, donor, L"ColorAndOpacity") || !CloneProp(button, donor, L"BackgroundColor") ||
        !CopyByte(button, donor, L"IsFocusable") || !U::SetContent(button, label))
        return false;
    void* const slot = NS::SlotOf(label);
    void* const theirs = NS::SlotOf(donorLabel);
    return slot && theirs && CloneProp(label, donorLabel, L"Font") && CloneProp(label, donorLabel, L"ColorAndOpacity") &&
           CloneProp(label, donorLabel, L"ShadowOffset") && CloneProp(label, donorLabel, L"ShadowColorAndOpacity") &&
           CopyByte(label, donorLabel, L"Justification") && CloneProp(slot, theirs, L"Padding") &&
           CopyByte(slot, theirs, L"HorizontalAlignment") && CopyByte(slot, theirs, L"VerticalAlignment");
}

// The Binds button's place in the row, for ours, ours kButtonWidth times as wide; through the slot's own setters.
bool CopyRowSlot(void* slot, void* donor) {
    auto* const from = static_cast<uint8_t*>(donor);
    ChildSize size;
    std::memcpy(&size, from + P::off::UHorizontalBoxSlot_Size, sizeof(size));
    size.value *= kButtonWidth;
    constexpr int32_t kMargin = 4 * sizeof(float);
    return U::CallOneValue(slot, L"HorizontalBoxSlot", L"SetSize", &size, sizeof(size)) &&
           U::CallOneValue(slot, L"HorizontalBoxSlot", L"SetPadding", from + P::off::UHorizontalBoxSlot_Padding, kMargin) &&
           U::CallOneValue(slot, L"HorizontalBoxSlot", L"SetHorizontalAlignment", from + P::off::UHorizontalBoxSlot_HAlign, 1) &&
           U::CallOneValue(slot, L"HorizontalBoxSlot", L"SetVerticalAlignment", from + P::off::UHorizontalBoxSlot_VAlign, 1);
}

// The button row made wider by our button, so the game's three keep their width. The row stands at a point of its canvas and
// its width is its slot's right offset; `donorValue` is the fill share our button is a multiple of. False for a row of any
// other shape, which is left as it is.
bool Widen(void* row, float donorValue) {
    void* const slot = NS::SlotOf(row);
    void* const cls = slot ? R::ClassOf(slot) : nullptr;
    const int32_t layout = cls ? R::FindPropertyOffset(cls, L"LayoutData") : -1;
    void* const type = cls ? R::PropertyInnerStruct(cls, L"LayoutData") : nullptr;
    if (layout < 0 || !type) return false;
    int32_t offsetsAt = -1, anchorsAt = -1;
    for (const auto& f : R::EnumerateStructFields(type)) {
        if (::_wcsicmp(f.name.c_str(), L"Offsets") == 0) offsetsAt = layout + f.offset;
        if (::_wcsicmp(f.name.c_str(), L"Anchors") == 0) anchorsAt = layout + f.offset;
    }
    if (offsetsAt < 0 || anchorsAt < 0) return false;
    float margin[4];    // left, top, right, bottom
    float anchors[4];   // minimum x and y, maximum x and y
    std::memcpy(margin, static_cast<uint8_t*>(slot) + offsetsAt, sizeof(margin));
    std::memcpy(anchors, static_cast<uint8_t*>(slot) + anchorsAt, sizeof(anchors));
    float shares = 0.f;
    const int32_t n = U::ChildCount(row);
    for (int32_t i = 0; i < n; ++i) {
        void* const theirs = NS::SlotOf(U::ChildAt(row, i));
        if (!theirs) return false;
        ChildSize size;
        std::memcpy(&size, static_cast<uint8_t*>(theirs) + P::off::UHorizontalBoxSlot_Size, sizeof(size));
        shares += size.value;
    }
    if (anchors[0] != anchors[2] || shares <= 0.f || margin[2] <= 0.f) return false;
    Section& sec = Sec();
    std::memcpy(sec.rowOffsets, margin, sizeof(margin));
    margin[2] += margin[2] / shares * donorValue * kButtonWidth;
    if (!U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", margin, sizeof(margin))) return false;
    sec.rowSlot.Set(slot);
    return true;
}

void OnPress(void* widget, void* /*params*/) {
    if (g_stays || !Sec().pageButton.Is(widget)) return;
    ShowPage(PageShown() == Page::Game ? Page::Ours : Page::Game);
}

}  // namespace

void* MakeList(void* settings, const char** why) {
    void* const game = NS::DonorField(settings, L"scrollboxRoot");
    if (!ExpectClass(game, L"ScrollBox", L"scrollboxRoot", why)) return nullptr;
    void* const canvas = U::WidgetParent(game);
    if (!ExpectClass(canvas, L"CanvasPanel", L"parent of scrollboxRoot", why)) return nullptr;  // deslop: allow raw-string -- a reflected class name, never shown
    void* const donorSlot = NS::SlotOf(game);
    const std::optional<uint8_t> vis = U::WidgetVisibility(game);
    void* const list = NS::Spawn(L"ScrollBox", canvas);
    if (!donorSlot || !vis || !list || !CloneProp(list, game, L"WidgetStyle") || !CloneProp(list, game, L"WidgetBarStyle") ||
        !CloneProp(list, game, L"ScrollbarThickness") || !CloneProp(list, game, L"ScrollbarPadding") ||
        !CopyByte(list, game, L"AlwaysShowScrollbar")) {
        *why = "a list of our own could not be made like the game's";
        return nullptr;
    }
    E::SetWidgetVisibility(list, kCollapsed);
    void* const slot = U::AddChild(canvas, list);
    if (!slot || !CopyPlace(slot, donorSlot)) {
        if (slot) U::RemoveChild(canvas, list);
        *why = "our list could not be put where the game's stands";
        return nullptr;
    }
    Section& sec = Sec();
    sec.gameList.Set(game);
    sec.gameVis = *vis;
    sec.scroll.Set(list);
    return list;
}

bool AddButton(void* settings, void (*shown)(), const char** why) {
    g_shown = shown;
    void* const binds = NS::DonorField(settings, L"button_binds");
    if (!ExpectClass(binds, L"Button", L"button_binds", why)) return false;
    void* const row = U::WidgetParent(binds);
    if (!ExpectClass(row, L"HorizontalBox", L"parent of button_binds", why)) return false;
    void* const theirs = U::ChildAt(binds, 0);
    if (!ExpectClass(theirs, L"TextBlock", L"label of button_binds", why)) return false;
    void* const donorSlot = NS::SlotOf(binds);
    void* const button = NS::Spawn(P::name::ButtonClass, row);
    void* const label = button ? NS::Spawn(P::name::TextBlockClass, button) : nullptr;
    if (!donorSlot || !label || !Dress(button, label, binds, theirs)) {
        *why = "the page button could not be made like the screen's Binds button";
        return false;
    }
    ChildSize share;
    std::memcpy(&share, static_cast<uint8_t*>(donorSlot) + P::off::UHorizontalBoxSlot_Size, sizeof(share));
    if (!Widen(row, share.value))   // before ours is added: it counts the game's buttons
        UE_LOGW("%s: the settings screen's button row could not be widened: its buttons share the width", kTag);
    void* const slot = U::AddChild(row, button);
    Section& sec = Sec();
    sec.pageButton.Set(button);
    sec.pageLabel.Set(label);
    if (!slot || !CopyRowSlot(slot, donorSlot) || !ue_wrap::widget_click::BindClicked(button, &OnPress)) {
        *why = "the page button could not be put in the screen's button row";
        return false;
    }
    Relabel();
    return true;
}

void Remove() {
    Section& sec = Sec();
    if (void* const button = sec.pageButton.Get()) {
        ue_wrap::widget_click::Unbind(button);
        if (void* const row = U::WidgetParent(button)) U::RemoveChild(row, button);
    }
    if (void* const slot = sec.rowSlot.Get())
        U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", sec.rowOffsets, sizeof(sec.rowOffsets));
    if (void* const list = sec.scroll.Get())
        if (void* const canvas = U::WidgetParent(list)) U::RemoveChild(canvas, list);
    if (void* const game = sec.gameList.Get()) E::SetWidgetVisibility(game, sec.gameVis);
}

void Relabel() {
    Section& sec = Sec();
    void* const label = sec.pageLabel.Get();
    if (!label) return;
    const char* const word = sec.ours ? l10n::Tc("button", "Game settings") : l10n::Tc("button", "Multiplayer");
    E::SetWidgetText(label, coop::text::FromUtf8Lossy(word).c_str());
}

void Describe(const std::string& text) {
    void* const settings = Sec().settings.Get();
    if (!settings) return;
    // No slot: the screen's function takes the text as it is given.
    if (!calls::SetText(settings, nullptr, L"changeDescription", L"text", coop::text::FromUtf8Lossy(text.c_str()).c_str()))
        UE_LOGW("%s: the foot's description could not be written", kTag);
}

}  // namespace detail::page

bool ShowPage(Page page) {
    if (!Built()) return false;
    detail::Section& sec = detail::Sec();
    void* const game = sec.gameList.Get();
    void* const ours = sec.scroll.Get();
    if (!game || !ours) return false;
    const bool show = page == Page::Ours;
    ue_wrap::engine::SetWidgetVisibility(game, show ? detail::page::kCollapsed : sec.gameVis);
    ue_wrap::engine::SetWidgetVisibility(ours, show ? sec.gameVis : detail::page::kCollapsed);
    sec.ours = show;
    detail::page::Relabel();
    detail::page::Describe("");   // a text about the other page does not stand under this one
    if (show && detail::page::g_shown) detail::page::g_shown();
    return true;
}

Page PageShown() { return detail::Sec().ours ? Page::Ours : Page::Game; }

void* PageButton() { return Built() ? detail::Sec().pageButton.Get() : nullptr; }

void* GameScroll() { return Built() ? detail::Sec().gameList.Get() : nullptr; }

void DevPageStays(bool on) { detail::page::g_stays = on; }

}  // namespace ui::mod_settings
