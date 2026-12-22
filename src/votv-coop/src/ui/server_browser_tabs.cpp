// ui/server_browser_tabs.cpp -- see ui/server_browser_tabs.h.

#include "ui/server_browser_tabs.h"

#include "coop/net/master_slots.h"
#include "coop/text/utf8_codec.h"   // a translated label is not ASCII, and every widget text goes through one codec
#include "l10n/l10n.h"
#include "ui/native_tabs.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>
#include <vector>

namespace ui::server_browser_tabs {
namespace {

namespace slots = coop::net::master_slots;
namespace WC = ue_wrap::widget_click;

ui::native_tabs::Tabs g_tabs;   // built once per menu instance

}  // namespace

bool Build(void* strip, void* donorBtn) {
    Forget();
    if (!strip) return false;
    std::vector<std::wstring> labels;
    // The stored label is a config and log value; only the drawn text is looked up.
    for (const slots::Slot& slot : slots::List())
        labels.push_back(coop::text::FromUtf8Lossy(l10n::Tc("master tab", slot.label.c_str())));
    if (!g_tabs.Build(strip, donorBtn, labels)) return false;
    g_tabs.Paint(slots::SelectedIndex());
    UE_LOGI("server_browser_tabs: %d master tab(s) built, %s chosen", g_tabs.Count(), slots::Selected().label.c_str());
    return true;
}

void Forget() { g_tabs.Forget(); }

void Sync() { g_tabs.Paint(slots::SelectedIndex()); }

bool BindClicked(ue_wrap::widget_click::Handler onClicked) {
    for (int i = 0; i < g_tabs.Count(); ++i)
        if (!WC::BindClicked(g_tabs.Button(i), onClicked)) return false;
    return g_tabs.Count() > 0;
}

bool Choose(void* widget) {
    const int hit = g_tabs.IndexOf(widget);
    if (hit < 0) return false;
    const bool switched = (hit != slots::SelectedIndex());
    // A click on the tab already chosen is still this strip's click: it repaints and changes nothing else.
    if (switched) slots::Select(hit);
    g_tabs.Paint(slots::SelectedIndex());
    return switched;
}

int Count() { return g_tabs.Count(); }

void* Tab(int i) { return g_tabs.Button(i); }

}  // namespace ui::server_browser_tabs
