// ui/server_browser_tabs.cpp -- see ui/server_browser_tabs.h.

#include "ui/server_browser_tabs.h"

#include "coop/net/master_slots.h"
#include "coop/text/utf8_codec.h"   // a translated label is not ASCII, and every widget text goes through one codec
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>
#include <vector>

namespace ui::server_browser_tabs {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace slots = coop::net::master_slots;
namespace WC = ue_wrap::widget_click;

// A tab is a list row's box in a row of its own: the same frame, a shorter height (a label, not a
// server), and the kit's list gap between neighbours.
constexpr float kTabH        = 38.f;
constexpr float kTabBorderPx = 2.f;
constexpr int   kLabelPx     = 18;
// The label keeps clear of the frame: the ring's rendered width and a margin.
constexpr float kLabelInsetPx = NS::kNativeRingPx + 4.f;
// EStretch::ScaleToFit and EStretchDirection::DownOnly: the two tabs share the list's width, and a
// long label is shrunk whole to fit its tab rather than cut.
constexpr uint8_t kScaleToFit = 2, kDownOnly = 1;

// What a tab was last drawn as, so a pointer move redraws the tabs it changed, not the strip.
constexpr int kLookSelected = 1, kLookLit = 2, kLookNever = -1;

struct TabParts {
    void* btn  = nullptr;   // the hit target: a flat UButton round the whole tab, the source of its click and hover events
    void* edge = nullptr;   // the frame, lit by the pointer
    void* face = nullptr;   // the fill, the selection
    void* text = nullptr;   // the label, lit by the pointer
    int   look = kLookNever;
};
std::vector<TabParts> g_tabs;   // built once per menu instance
int  g_hover = -1;

// Draws each tab whose look changed; `all` draws every tab (a screen just shown).
void Paint(bool all) {
    const int sel = slots::SelectedIndex();
    for (int i = 0; i < static_cast<int>(g_tabs.size()); ++i) {
        TabParts& t = g_tabs[static_cast<size_t>(i)];
        const bool selected = (i == sel);
        const bool hovered = (i == g_hover);
        const bool lit = NS::PointerLit(hovered, selected);
        const int look = (selected ? kLookSelected : 0) | (lit ? kLookLit : 0);
        if (!all && look == t.look) continue;
        NS::ApplySelectableSkin(t.face, t.edge, hovered, selected);
        if (t.text) E::SetTextBlockColorDispatch(t.text, lit ? NS::Hover() : NS::Accent());
        t.look = look;
    }
}

// The tab whose button is `widget`, or -1.
int IndexOf(void* widget) {
    if (!widget) return -1;
    for (int i = 0; i < static_cast<int>(g_tabs.size()); ++i)
        if (g_tabs[static_cast<size_t>(i)].btn == widget) return i;
    return -1;
}

// Hover lights the frame and the label of the tab under the pointer; only the tabs whose look changed repaint.
void OnTabHovered(void* widget, void* /*params*/) {
    const int i = IndexOf(widget);
    if (i < 0 || i == g_hover) return;
    g_hover = i;
    Paint(false);
}

void OnTabUnhovered(void* widget, void* /*params*/) {
    const int i = IndexOf(widget);
    if (i < 0 || i != g_hover) return;
    g_hover = -1;
    Paint(false);
}

}  // namespace

bool Build(void* parent) {
    Forget();
    if (!parent) return false;
    const std::vector<slots::Slot> list = slots::List();
    void* strip = NS::Spawn(L"HorizontalBox", parent);
    if (!strip) return false;
    if (void* s = NS::AddVFill(parent, strip, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, NS::kListGapPx);
    for (size_t i = 0; i < list.size(); ++i) {
        TabParts t;
        void* box = NS::Spawn(L"SizeBox", strip);
        t.btn = box ? NS::Spawn(L"Button", box) : nullptr;
        if (!box || !t.btn) return false;
        U::SetSizeBoxHeight(box, kTabH);
        void* ovl = NS::AddFramedBox(t.btn, NS::RowBg(), kTabBorderPx);
        void* fit = ovl ? NS::Spawn(L"ScaleBox", ovl) : nullptr;
        if (!ovl || !fit) return false;
        // Filled both ways, so the tab's width is the one bound on the label: centred vertically,
        // the box would be given only the height it asked for, and its scale would feed back into
        // it.
        if (void* s = U::AddChild(ovl, fit)) {
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                            NS::kFill, NS::kFill);
            NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, kLabelInsetPx, 0.f,
                               kLabelInsetPx, 0.f);
        }
        if (!U::SetScaleBoxFit(fit, kScaleToFit, kDownOnly)) return false;
        // The stored label is a config and log value; only the drawn text is looked up.
        const std::wstring wide = coop::text::FromUtf8Lossy(l10n::Tc("master tab", list[i].label.c_str()));
        // The fit box's one child, centred by its slot's defaults.
        t.text = NS::AddText(fit, wide.c_str(), kLabelPx, NS::Accent(), NS::kJustCenter, 0.f);
        // The kit's box does not attach itself: the button takes the frame as its one child, flat, and the SizeBox takes the
        // button, so a click and a hover anywhere on the tab are the button's.
        if (!U::WrapFlat(t.btn, ovl) || !U::SetContent(box, t.btn)) return false;
        NS::FramedParts parts;
        if (!t.text || !NS::FramedBoxParts(ovl, parts)) return false;
        t.edge = parts.edge;
        t.face = parts.face;
        // Equal widths across the strip, the list's gap between neighbours and none after the last.
        if (void* s = NS::AddHFill(strip, box, 1.f, NS::kFill, NS::kFill))
            NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f,
                               i + 1 < list.size() ? NS::kListGapPx : 0.f, 0.f);
        g_tabs.push_back(t);
    }
    Paint(true);
    UE_LOGI("server_browser_tabs: %zu master tab(s) built, %s chosen", g_tabs.size(),
            slots::Selected().label.c_str());
    return true;
}

void Forget() {
    // The event rows go with the pointers: a row left in the table would keep answering for a widget that died with its menu.
    for (const TabParts& t : g_tabs) WC::Unbind(t.btn);
    g_tabs.clear();
    g_hover = -1;
}

void Sync() {
    if (!g_tabs.empty()) Paint(true);
}

bool BindHover() {
    for (const TabParts& t : g_tabs)
        if (!WC::BindDelegate(t.btn, L"OnHovered", &OnTabHovered) ||
            !WC::BindDelegate(t.btn, L"OnUnhovered", &OnTabUnhovered))
            return false;
    return !g_tabs.empty();
}

bool BindClicked(ue_wrap::widget_click::Handler onClicked) {
    for (const TabParts& t : g_tabs)
        if (!WC::BindClicked(t.btn, onClicked)) return false;
    return !g_tabs.empty();
}

bool Choose(void* widget) {
    const int hit = IndexOf(widget);
    if (hit < 0) return false;
    const bool switched = (hit != slots::SelectedIndex());
    // A click on the tab already chosen is still this strip's click: it repaints and changes nothing else.
    if (switched) slots::Select(hit);
    Paint(false);
    return switched;
}

int Count() { return static_cast<int>(g_tabs.size()); }

void* Tab(int i) {
    return (i >= 0 && i < static_cast<int>(g_tabs.size())) ? g_tabs[static_cast<size_t>(i)].btn
                                                            : nullptr;
}

}  // namespace ui::server_browser_tabs
