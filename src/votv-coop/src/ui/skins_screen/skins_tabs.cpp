// ui/skins_screen/skins_tabs.cpp -- the Skins screen's two tabs: the strip over the body and the two bodies, both built
// once with the page, one of them shown. See ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "l10n/l10n.h"
#include "ui/native_tabs.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

namespace ui::skins_screen::detail::tabs {
namespace {

namespace NS = ui::native_screen;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;

ui::native_tabs::Tabs g_strip;
void* g_box[2] = {};   // of each body: the sized box, which takes no room while it is collapsed
void* g_body[2] = {};
PickedFn g_picked = nullptr;

void OnClicked(void* widget, void*) {
    const int at = g_strip.IndexOf(widget);
    if (at >= 0 && g_picked) g_picked(static_cast<Tab>(at));
}

}  // namespace

bool Build(void* column, void* donorBtn, PickedFn picked) {
    Forget();
    g_picked = picked;
    void* const strip = BuildBand(column, kTabsBandH, nullptr);
    if (!strip || !g_strip.Build(strip, donorBtn, {Wide(l10n::T("My skins")), Wide(l10n::T("Convert a model"))}))
        return false;
    for (int i = 0; i < g_strip.Count(); ++i)
        if (!WC::BindClicked(g_strip.Button(i), &OnClicked)) return false;
    for (int i = 0; i < 2; ++i) {
        g_body[i] = BuildBand(column, kBodyH, &g_box[i]);
        if (!g_body[i]) return false;
    }
    return true;
}

void* Body(Tab tab) { return g_body[static_cast<int>(tab)]; }

void* Button(Tab tab) { return g_strip.Button(static_cast<int>(tab)); }

void Show(Tab tab) {
    g_strip.Paint(static_cast<int>(tab));
    for (int i = 0; i < 2; ++i)
        E::SetWidgetVisibility(g_box[i], i == static_cast<int>(tab) ? 4 : 1);   // SelfHitTestInvisible / Collapsed
}

void Forget() {
    g_strip.Forget();
    g_box[0] = g_box[1] = g_body[0] = g_body[1] = nullptr;
    g_picked = nullptr;
}

}  // namespace ui::skins_screen::detail::tabs
