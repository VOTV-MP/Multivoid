// ui/server_browser_tabs.cpp -- see ui/server_browser_tabs.h.

#include "ui/server_browser_tabs.h"

#include "coop/net/master_slots.h"
#include "coop/text/utf8_codec.h"   // a translated label is not ASCII, and every widget text goes through one codec
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>
#include <vector>

namespace ui::server_browser_tabs {
namespace {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace slots = coop::net::master_slots;
namespace WC = ue_wrap::widget_click;

// The gap between two tabs.
constexpr float kTabGapPx = 8.f;
// The Settings top strip's buttons are 32 high.
constexpr float kTabH = 32.f;

struct TabParts {
    void* btn  = nullptr;   // the shell's button: the source of the tab's click
    int   look = -1;        // what it was last drawn as (1 chosen, 0 not), -1 never
};
std::vector<TabParts> g_tabs;   // built once per menu instance

// Draws each tab whose look changed; `all` draws every tab (a screen just shown). The chosen tab is tinted as a picked
// card is, the others keep the button's own brushes.
void Paint(bool all) {
    const int sel = slots::SelectedIndex();
    for (int i = 0; i < static_cast<int>(g_tabs.size()); ++i) {
        TabParts& t = g_tabs[static_cast<size_t>(i)];
        const int look = (i == sel) ? 1 : 0;
        if (!all && look == t.look) continue;
        U::SetButtonBackground(t.btn, look ? NS::CardPicked() : NS::Plain());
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

}  // namespace

bool Build(void* strip, void* donorBtn) {
    Forget();
    if (!strip) return false;
    const std::vector<slots::Slot> list = slots::List();
    for (size_t i = 0; i < list.size(); ++i) {
        // The stored label is a config and log value; only the drawn text is looked up.
        const std::wstring wide = coop::text::FromUtf8Lossy(l10n::Tc("master tab", list[i].label.c_str()));
        TabParts t;
        // A button 32 high, content-wide, left-aligned, with the gap to the next.
        void* box = nullptr;
        t.btn = NS::BuildSizedButton(strip, donorBtn, wide.c_str(), NS::kFooterBtnPx, 0.f, kTabH, &box);
        if (!t.btn) return false;
        NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kTabGapPx, 0.f);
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
}

void Sync() {
    if (!g_tabs.empty()) Paint(true);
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
