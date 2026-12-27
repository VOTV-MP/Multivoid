// ui/skins_screen/skins_tabs.cpp -- what stands around the Skins screen's three tabs: the strip over the body, the three
// bodies, one of them shown, and the footer under them. All built once with the page. See ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "l10n/l10n.h"
#include "ui/native_tabs.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

namespace ui::skins_screen::detail::tabs {
namespace {

namespace NS = ui::native_screen;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;

constexpr int kTabs = 3;

ui::native_tabs::Tabs g_strip;
void* g_box[kTabs] = {};   // of each body: the sized box, which takes no room while it is collapsed
void* g_body[kTabs] = {};
PickedFn g_picked = nullptr;
void* g_back = nullptr;
void* g_open = nullptr;      // the primary button of My skins and of the model catalog
void* g_convert = nullptr;   // ... and the converter's
void* g_line = nullptr;

void OnClicked(void* widget, void*) {
    const int at = g_strip.IndexOf(widget);
    if (at >= 0 && g_picked) g_picked(static_cast<Tab>(at));
}

}  // namespace

bool Build(void* column, void* donorBtn, PickedFn picked) {
    Forget();
    g_picked = picked;
    void* const strip = BuildBand(column, kTabsBandH, nullptr);
    if (!strip || !g_strip.Build(strip, donorBtn,
                                 {Wide(l10n::T("My skins")), Wide(l10n::T("Model catalog")), Wide(l10n::T("Convert a model"))}))
        return false;
    for (int i = 0; i < g_strip.Count(); ++i)
        if (!WC::BindClicked(g_strip.Button(i), &OnClicked)) return false;
    for (int i = 0; i < kTabs; ++i) {
        g_body[i] = BuildBand(column, kBodyH, &g_box[i]);
        if (!g_body[i]) return false;
    }
    return true;
}

void* Body(Tab tab) { return g_body[static_cast<int>(tab)]; }

void* Button(Tab tab) { return g_strip.Button(static_cast<int>(tab)); }

void Show(Tab tab) {
    g_strip.Paint(static_cast<int>(tab));
    for (int i = 0; i < kTabs; ++i)
        E::SetWidgetVisibility(g_box[i], i == static_cast<int>(tab) ? 4 : 1);   // SelfHitTestInvisible / Collapsed
}

bool BuildFooter(void* column, void* donorBtn, WC::Handler clicked) {
    void* const footer = BuildBand(column, NS::kFooterBandH, nullptr);
    if (!footer) return false;
    g_back = NS::BuildFooterBack(footer, donorBtn, Wide(l10n::T("Back")).c_str());
    void* const status = g_back ? NS::BuildFooterStatus(footer) : nullptr;
    g_line = status ? NS::AddText(status, L"", 12, NS::Dim(), NS::kJustCenter, 0.f) : nullptr;
    if (!g_line) return false;
    U::SetAutoWrapText(g_line, true);
    g_open = NS::BuildFooterPrimary(footer, donorBtn, Wide(l10n::T("Open the folder")).c_str());
    g_convert = g_open ? NS::BuildFooterPrimary(footer, donorBtn, Wide(l10n::Tc("button", "Convert")).c_str()) : nullptr;
    for (void* const button : {g_back, g_open, g_convert})
        if (!button || !WC::BindClicked(button, clicked)) return false;
    return true;
}

void ShowFooter(Tab tab, const char* line, bool canConvert) {
    const bool convert = tab == Tab::Convert;
    Say(g_line, line);
    NS::SetFooterButtonShown(g_open, !convert);
    NS::SetFooterButtonShown(g_convert, convert);
    if (convert) NS::SetFooterButtonEnabled(g_convert, canConvert);
}

void* BackButton() { return g_back; }

void* ConvertButton() { return g_convert; }

std::wstring FooterText() { return Said(g_line); }

void Forget() {
    for (void* const button : {g_back, g_open, g_convert})
        if (button) WC::Unbind(button);
    g_back = g_open = g_convert = g_line = nullptr;
    g_strip.Forget();
    for (int i = 0; i < kTabs; ++i) g_box[i] = g_body[i] = nullptr;
    g_picked = nullptr;
}

}  // namespace ui::skins_screen::detail::tabs
