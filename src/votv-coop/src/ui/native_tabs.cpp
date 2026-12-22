// ui/native_tabs.cpp -- see ui/native_tabs.h.

#include "ui/native_tabs.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

namespace ui::native_tabs {
namespace {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;

// The gap between two tabs.
constexpr float kTabGapPx = 8.f;
// The Settings top strip's buttons are 32 high.
constexpr float kTabH = 32.f;

}  // namespace

bool Tabs::Build(void* strip, void* donorBtn, const std::vector<std::wstring>& labels) {
    Forget();
    if (!strip) return false;
    for (const std::wstring& label : labels) {
        Tab t;
        // A button 32 high, content-wide, left-aligned, with the gap to the next.
        void* box = nullptr;
        t.btn = NS::BuildSizedButton(strip, donorBtn, label.c_str(), NS::kFooterBtnPx, 0.f, kTabH, &box);
        if (!t.btn) return false;
        NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kTabGapPx, 0.f);
        tabs_.push_back(t);
    }
    return true;
}

void Tabs::Forget() {
    // The event rows go with the pointers: a row left in the table would keep answering for a widget that died with its menu.
    for (const Tab& t : tabs_) WC::Unbind(t.btn);
    tabs_.clear();
}

void Tabs::Paint(int chosen) {
    for (int i = 0; i < Count(); ++i) {
        Tab& t = tabs_[static_cast<size_t>(i)];
        const int look = (i == chosen) ? 1 : 0;
        if (look == t.look) continue;
        U::SetButtonBackground(t.btn, look ? NS::CardPicked() : NS::Plain());
        t.look = look;
    }
}

int Tabs::IndexOf(void* widget) const {
    if (!widget) return -1;
    for (int i = 0; i < Count(); ++i)
        if (tabs_[static_cast<size_t>(i)].btn == widget) return i;
    return -1;
}

void* Tabs::Button(int i) const {
    return (i >= 0 && i < Count()) ? tabs_[static_cast<size_t>(i)].btn : nullptr;
}

}  // namespace ui::native_tabs
