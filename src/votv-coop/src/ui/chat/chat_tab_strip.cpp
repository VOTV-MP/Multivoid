// ui/chat/chat_tab_strip.cpp -- see ui/chat/chat_tab_strip.h.
//
// A button's label is two texts here, not one: the channel's name, cut at the tab's share of the width, and the unread
// count, which is never cut.

#include "ui/chat/chat_tab_strip.h"

#include "coop/comms/chat_table.h"
#include "coop/comms/chat_tabs.h"
#include "coop/comms/chat_words.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/native_tabs.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"

#include <array>
#include <cstdio>

namespace ui::chat_tab_strip {
namespace {

namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;
namespace CT = coop::chat_table;
namespace TB = coop::chat_tabs;
namespace CW = coop::chat_words;
using coop::chat_channels::kMaxRows;

constexpr float kGapPx = 8.f;      // what ui/native_tabs leaves after each tab
constexpr float kPadPx = 16.f;     // beside a button's label, as ui/native_screen pads one
constexpr float kCountPx = 40.f;   // the room a count takes, "(99+)" at the tabs' text size
constexpr int kMostShown = 99;     // past it the count reads "99+"
constexpr uint8_t kCollapsed = 1, kSelfHitTestInvisible = 4;

struct Tab {
    uint16_t id = 0;
    void* nameBox = nullptr;     // the name's cut
    void* name = nullptr;
    void* count = nullptr;
    std::string words;           // as written
    int unread = -1;             // as written; -1 before the first
};

struct Strip {
    void* tree = nullptr;
    void* holder = nullptr;      // the SizeBox on the bar's canvas
    float width = 0.f;
    Clicked clicked = nullptr;
    ui::native_tabs::Tabs buttons;
    std::array<Tab, kMaxRows> tabs{};
    int count = 0;               // the tabs built
    int open = -1;
    uint32_t seen = 0;           // chat_tabs' revision, once synced
    bool synced = false;
    bool shown = false;
};

Strip g_strip;

std::string CountWords(int unread) {
    if (unread <= 0) return {};
    char text[16];
    if (unread > kMostShown) std::snprintf(text, sizeof(text), " (%d+)", kMostShown);
    else std::snprintf(text, sizeof(text), " (%d)", unread);
    return text;
}

// The game's own button the tabs are styled from: the save screen's Back, which the menu widget the gamemode holds has
// in a world too (ui/host_tools takes the same one).
void* DonorButton() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    void* const switcher = NS::DonorField(menu, L"switcher_widgets");
    return NS::DonorField(NS::SwitcherChild(switcher, L"ui_saveSlots_C"), L"button_back");
}

void OnClicked(void* button, void*) {
    const int i = g_strip.buttons.IndexOf(button);
    if (i >= 0 && i < g_strip.count && g_strip.clicked) g_strip.clicked(g_strip.tabs[static_cast<size_t>(i)].id);
}

// The button's one label gives way to the name and the count. Before the button is on the screen.
bool Label(void* button, Tab& tab) {
    void* const tree = g_strip.tree;
    void* const pair = NS::Spawn(L"HorizontalBox", tree);
    void* const box = pair ? NS::Spawn(L"SizeBox", tree) : nullptr;
    void* const name = box ? NS::Spawn(P::name::TextBlockClass, tree) : nullptr;
    void* const count = name ? NS::Spawn(P::name::TextBlockClass, tree) : nullptr;
    if (!count) return false;
    for (void* text : {name, count}) U::StyleTextBlock(text, NS::kFooterBtnPx, NS::BtnLabel(), NS::kJustLeft);
    U::SetContent(box, name);
    U::SetClipping(box, 1);   // EWidgetClipping::ClipToBounds
    U::AddChild(pair, box);
    U::AddChild(pair, count);
    if (!U::SetContent(button, pair)) return false;
    void* const slot = NS::ReadPtr(pair, static_cast<int32_t>(P::off::UWidget_Slot));
    if (!slot) return false;
    static_cast<uint8_t*>(slot)[P::off::UButtonSlot_HAlign] = NS::kCenter;
    static_cast<uint8_t*>(slot)[P::off::UButtonSlot_VAlign] = NS::kCenter;
    NS::SetSlotPadding(slot, P::off::UButtonSlot_Padding, kPadPx, 0.f, kPadPx, 0.f);
    tab.nameBox = box;
    tab.name = name;
    tab.count = count;
    return true;
}

void Show(bool shown) {
    if (shown == g_strip.shown) return;
    g_strip.shown = shown;
    E::SetWidgetVisibility(g_strip.holder, shown ? kSelfHitTestInvisible : kCollapsed);
}

void DropTabs() {
    g_strip.buttons.Forget();
    g_strip.tabs = {};
    g_strip.count = 0;
    g_strip.open = -1;
}

// A button per tab, built apart and put into the holder whole.
bool Rebuild(const TB::Model& model) {
    DropTabs();
    void* const row = NS::Spawn(L"HorizontalBox", g_strip.tree);
    void* const donor = DonorButton();
    const std::vector<std::wstring> blank(static_cast<size_t>(model.Count()));
    if (!row || !donor || !g_strip.buttons.Build(row, donor, blank)) return false;
    for (int i = 0; i < model.Count(); ++i) {
        Tab& tab = g_strip.tabs[static_cast<size_t>(i)];
        void* const button = g_strip.buttons.Button(i);
        tab.id = model.Id(i);
        if (!Label(button, tab) || !WC::BindClicked(button, &OnClicked)) return false;
    }
    E::SetWidgetVisibility(row, kSelfHitTestInvisible);
    if (!U::SetContent(g_strip.holder, row)) return false;
    g_strip.count = model.Count();
    return true;
}

bool SameTabs(const TB::Model& model) {
    if (model.Count() != g_strip.count) return false;
    for (int i = 0; i < g_strip.count; ++i)
        if (g_strip.tabs[static_cast<size_t>(i)].id != model.Id(i)) return false;
    return true;
}

// Each tab's name and count, written where they changed.
void Write(const TB::Model& model) {
    const auto table = CT::Current();
    // A tab's share of the width, less what stands beside its name.
    const float room = g_strip.width / static_cast<float>(g_strip.count) - kGapPx - 2.f * kPadPx;
    for (int i = 0; i < g_strip.count; ++i) {
        Tab& tab = g_strip.tabs[static_cast<size_t>(i)];
        const coop::chat_channels::Channel* const channel = CT::Find(*table, tab.id);
        if (!channel) continue;
        std::string words = CW::Name(*channel);
        if (words != tab.words) {
            tab.words = std::move(words);
            E::SetWidgetText(tab.name, coop::text::FromUtf8Lossy(tab.words.data(), tab.words.size()).c_str(),
                             !channel->name.empty());
        }
        const int unread = model.Unread(tab.id);
        if (unread == tab.unread) continue;
        tab.unread = unread;
        const std::string count = CountWords(unread);
        E::SetWidgetText(tab.count, coop::text::FromUtf8Lossy(count.data(), count.size()).c_str());
        U::SetSizeBoxMaxWidth(tab.nameBox, room - (unread > 0 ? kCountPx : 0.f));
    }
}

}  // namespace

bool Build(void* canvas, void* tree, float widthPx, float leftPx, float risePx, Clicked clicked) {
    Forget();
    void* const holder = NS::Spawn(L"SizeBox", tree);
    void* const slot = holder ? U::AddChild(canvas, holder) : nullptr;
    const float anchors[4] = {0.f, 0.5f, 0.f, 0.5f};
    const float alignment[2] = {0.f, 1.f};          // the strip's bottom-left corner stands on the place
    const float position[2] = {leftPx, -risePx};
    const bool autoSize = true;
    if (!slot || !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAlignment", alignment, sizeof(alignment)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetPosition", position, sizeof(position)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAutoSize", &autoSize, sizeof(autoSize)))
        return false;
    E::SetWidgetVisibility(holder, kCollapsed);
    g_strip.tree = tree;
    g_strip.holder = holder;
    g_strip.width = widthPx;
    g_strip.clicked = clicked;
    return true;
}

void Sync() {
    if (!g_strip.holder) return;
    if (g_strip.synced && TB::Revision() == g_strip.seen) return;
    const TB::Model& model = TB::Now();
    g_strip.synced = true;
    g_strip.seen = TB::Revision();   // a failed build is tried again at the next change, not at the next tick
    if (!model.Drawn()) {
        DropTabs();
        Show(false);
        return;
    }
    if (!SameTabs(model) && !Rebuild(model)) {
        UE_LOGW("chat_tab_strip: the tabs did not build (%d asked)", model.Count());
        DropTabs();
        Show(false);
        return;
    }
    Write(model);
    g_strip.open = model.IndexFor(model.Open());
    g_strip.buttons.Paint(g_strip.open);
    Show(true);
}

void Forget() {
    g_strip.buttons.Forget();
    g_strip = Strip{};
}

DrillView ReadForDrill() {
    DrillView view;
    view.shown = g_strip.shown;
    if (!view.shown) return view;
    for (int i = 0; i < g_strip.count; ++i) {
        const Tab& tab = g_strip.tabs[static_cast<size_t>(i)];
        view.labels.push_back(tab.words + CountWords(tab.unread));
    }
    view.open = g_strip.open;
    return view;
}

}  // namespace ui::chat_tab_strip
