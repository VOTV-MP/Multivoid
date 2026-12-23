// ui/host_tools/host_tools_window.cpp -- see ui/host_tools/host_tools_window.h.

#include "ui/host_tools/host_tools_window.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/world_cheats.h"
#include "coop/dev/dev_gate.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "coop/session/session_ended.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/event_binds.h"
#include "ui/host_tools/host_tools_creatures.h"
#include "ui/host_tools/host_tools_developer.h"
#include "ui/host_tools/host_tools_events.h"
#include "ui/host_tools/host_tools_items.h"
#include "ui/host_tools/host_tools_myself.h"
#include "ui/host_tools/host_tools_tab.h"
#include "ui/host_tools/host_tools_world.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/native_tabs.h"
#include "ui/native_text_field.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_focus.h"

#include <cstdint>
#include <vector>

namespace ui::host_tools::window {
namespace {

namespace E  = ue_wrap::engine;
namespace LG = coop::session::local_grants;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace SF = ui::native_surface;
namespace TF = ui::native_text_field;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

constexpr const char* kTag = "host_tools_window";
constexpr int   kWindowW = 1400, kWindowH = 810, kListW = 480;
constexpr int   kZOrder = 1000;        // beside the other windows of ours
constexpr float kStripPadPx = 6.f;     // above and below the tab strip
constexpr uint8_t kCollapsed = 1, kSelfHitTestInvisible = 4;

// A tab's three places in the frame, SizeBoxes laid out with the window and empty until the tab is built.
struct Slot {
    Tab& (*tab)();
    bool built = false;
    void* head = nullptr;
    void* list = nullptr;
    void* detail = nullptr;
};

// The tabs in the strip's order; Myself is every player's.
Slot g_slots[] = {{&ItemsTab}, {&EventsTab}, {&CreaturesTab}, {&WorldTab}, {&MyselfTab}, {&DeveloperTab}};
constexpr int kSlots = static_cast<int>(sizeof(g_slots) / sizeof(g_slots[0]));
constexpr int kMyself = 4;

// ---- state (game thread) ----

bool                    g_open = false;
SF::Handle              g_surface;
ue_wrap::CachedObjRef   g_root;
WF::Frame               g_frame;
void*                   g_strip = nullptr;        // the SizeBox that holds the strip
void*                   g_close = nullptr;
void*                   g_barDonor = nullptr;
void*                   g_buttonDonor = nullptr;
ui::native_tabs::Tabs   g_tabs;
int                     g_offered[kSlots] = {};   // the slot at each place of the strip
int                     g_places = 0;
int                     g_current = -1;           // the slot of the open tab
std::string             g_note;
std::string             g_status;                 // what the status line says
bool                    g_noFollow = false;

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

void WriteStatus() {
    if (!g_open || !g_root.Alive()) return;
    std::string line = !g_note.empty() ? g_note : coop::cheats::StatusLine(coop::cheats::LastStatus());
    if (line == g_status) return;
    g_status = std::move(line);
    E::SetWidgetText(g_frame.status, Wide(g_status).c_str());
}

// A tab's own sentence, standing over the last request's status; the tab gets it at its build.
void SetStatusNote(const std::string& utf8) {
    if (utf8 == g_note) return;
    g_note = utf8;
    WriteStatus();
}

// ---- the tabs ----

void ShowSlot(const Slot& s, bool on) {
    for (void* box : {s.head, s.list, s.detail})
        if (box) E::SetWidgetVisibility(box, on ? kSelfHitTestInvisible : kCollapsed);
}

// The window is on the screen by now, and a slot written there is not read again: the tab is built apart and goes into its
// places whole.
bool BuildSlot(Slot& s) {
    TabParts parts;
    parts.head = NS::Spawn(L"VerticalBox", s.head);
    parts.list = parts.head ? NS::Spawn(L"VerticalBox", s.list) : nullptr;
    parts.detail = parts.list ? NS::Spawn(L"VerticalBox", s.detail) : nullptr;
    if (!parts.detail) return false;
    parts.barDonor = g_barDonor;
    parts.buttonDonor = g_buttonDonor;
    parts.statusNote = &SetStatusNote;
    const bool built = s.tab().Build(parts);
    // Put in even when a part failed: what the tab bound stays alive until the window goes.
    return U::SetContent(s.head, parts.head) && U::SetContent(s.list, parts.list) && U::SetContent(s.detail, parts.detail) &&
           built;
}

// The tab of `slot` comes up, built at its first showing, and reads what it shows.
void Select(int slot) {
    if (slot != g_current) {
        if (g_current >= 0) {
            g_slots[g_current].tab().Hide();
            ShowSlot(g_slots[g_current], false);
            SetStatusNote(std::string());
        }
        g_current = slot;
        Slot& s = g_slots[slot];
        if (!s.built) {
            s.built = BuildSlot(s);
            if (!s.built) UE_LOGE("%s: the tab '%s' did not build", kTag, s.tab().Name());
        }
        ShowSlot(s, true);
        E::SetWidgetVisibility(g_frame.listBox, s.tab().TwoPane() ? kSelfHitTestInvisible : kCollapsed);
    }
    if (g_slots[g_current].built) g_slots[g_current].tab().Show();
    for (int place = 0; place < g_places; ++place)
        if (g_offered[place] == g_current) g_tabs.Paint(place);
}

void OnTabClicked(void* button, void*) {
    const int place = g_tabs.IndexOf(button);
    if (place >= 0 && place < g_places) Select(g_offered[place]);
}

// The strip holds the tabs this player has now; built again only when they differ.
bool BuildStrip() {
    int offered[kSlots] = {};
    int places = 0;
    for (int i = 0; i < kSlots; ++i)
        if (g_slots[i].tab().Offered()) offered[places++] = i;
    bool same = places == g_places;
    for (int i = 0; same && i < places; ++i) same = offered[i] == g_offered[i];
    if (same) return true;

    g_tabs.Forget();
    void* const strip = NS::Spawn(L"HorizontalBox", g_strip);   // built apart, as a tab is
    std::vector<std::wstring> labels;
    for (int i = 0; i < places; ++i) labels.push_back(Wide(l10n::T(g_slots[offered[i]].tab().Name())));
    if (!strip || !g_tabs.Build(strip, g_buttonDonor, labels) || !U::SetContent(g_strip, strip)) return false;
    for (int i = 0; i < places; ++i) {
        if (!WC::BindClicked(g_tabs.Button(i), &OnTabClicked)) return false;
        g_offered[i] = offered[i];
    }
    g_places = places;
    return true;
}

// The tabs this player has and the open one read again, at the opening and at a change of right: the open tab stays while
// the player has it, else Myself takes its place.
void Follow() {
    if (!BuildStrip()) {
        UE_LOGE("%s: the tab strip did not build", kTag);
        return;
    }
    if (g_current < 0) Select(g_offered[0]);
    else Select(g_slots[g_current].tab().Offered() ? g_current : kMyself);
}

void OnRights(uint32_t, uint32_t) {
    if (!g_open || g_noFollow || !g_root.Alive()) return;
    if (HasContent()) Follow();
    else Close("nothing in it for this player now");
}

void OnStatusChanged() { WriteStatus(); }

// ---- closing ----

// What every way down shares; safe when the widgets are gone.
void Forget() {
    event_binds::CancelEventBindCapture();
    if (g_close) WC::Unbind(g_close);
    g_tabs.Forget();
    for (Slot& s : g_slots) {
        s.tab().Forget();
        s.built = false;
        s.head = s.list = s.detail = nullptr;
    }
    g_frame = WF::Frame{};
    g_strip = g_close = g_barDonor = g_buttonDonor = nullptr;
    g_places = 0;
    g_current = -1;
    g_note.clear();
    g_status.clear();
    g_root.Reset();
    g_open = false;
}

// The window is modal, so a box of a tab never sees Escape: the first press leaves the focused box and gives the keyboard
// back to the window, the next closes it.
void OnKey(SF::Key key) {
    if (key != SF::Key::Back) return;
    if (TF::LeaveFocused()) {
        U::SetUserFocus(g_root.Get());
        return;
    }
    Close("escape");
}

void OnCloseClicked(void*, void*) { Close("close button"); }

// A level travel, the menu going or a waiting dialog took the surface, and our widgets with it.
void OnReleased() {
    g_surface = SF::Handle{};
    Forget();
    UE_LOGI("%s: closed (released)", kTag);
}

void OnSessionEnd() { Close("session end"); }

// ---- the build ----

// The looks the game's own menu widget gives: the scroll bar of its settings and the Back button of its save screen.
bool FindDonors() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    void* const switcher = NS::DonorField(menu, L"switcher_widgets");
    void* const saveSlots = NS::SwitcherChild(switcher, L"ui_saveSlots_C");
    void* const settings = NS::SwitcherChild(switcher, L"ui_settings_C");
    g_barDonor = NS::DonorField(settings, L"scrollboxRoot");
    g_buttonDonor = NS::DonorField(saveSlots, L"button_back");
    return g_barDonor && g_buttonDonor;
}

void* Build() {
    WF::Spec spec;
    spec.title = l10n::T("Tools");
    spec.width = kWindowW;
    spec.height = kWindowH;
    spec.twoPaneListWidth = kListW;
    spec.tag = kTag;
    if (!WF::Build(spec, g_frame)) return nullptr;
    g_strip = NS::Spawn(L"SizeBox", g_frame.head);
    if (!g_strip) return nullptr;
    void* const slot = NS::AddVFill(g_frame.head, g_strip, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, kStripPadPx, 0.f, kStripPadPx);
    for (Slot& s : g_slots) {
        s.head = NS::Spawn(L"SizeBox", g_frame.head);
        s.list = s.head ? NS::Spawn(L"SizeBox", g_frame.listPane) : nullptr;
        s.detail = s.list ? NS::Spawn(L"SizeBox", g_frame.detailPane) : nullptr;
        if (!s.detail) return nullptr;
        NS::AddVFill(g_frame.head, s.head, 0.f, NS::kFill, NS::kTop);
        NS::AddVFill(g_frame.listPane, s.list, 1.f, NS::kFill, NS::kFill);
        NS::AddVFill(g_frame.detailPane, s.detail, 1.f, NS::kFill, NS::kFill);
        ShowSlot(s, false);
    }
    g_close = WF::AddButton(g_frame, l10n::T("Close"), 0.f);
    if (!g_close || !WC::BindClicked(g_close, &OnCloseClicked)) return nullptr;
    return g_frame.root;
}

// net.cheats went off: the window is the cheat menu, so it goes.
void OnCheatsChanged(bool on) {
    if (!on) Close("cheats are off");
}

}  // namespace

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    coop::cheats::world_cheats::AddChangeListener(&OnCheatsChanged);
    LG::AddBitsObserver(&OnRights);
    coop::cheats::statusChanged.Add(&OnStatusChanged);
    coop::session_ended::surfaces.Add(&OnSessionEnd);
    items::Install();
    events::Install();
}

void Open() {
    if (g_open) return;
    if (!FindDonors()) {
        UE_LOGW("%s: the game's menu widget or a donor in it is not there -- not opened", kTag);
        return;
    }
    void* const root = Build();
    if (!root) {
        UE_LOGE("%s: the window did not build", kTag);
        Forget();
        return;
    }
    g_root.Set(root);
    SF::Callbacks callbacks;
    callbacks.onKey = &OnKey;
    callbacks.onReleased = &OnReleased;
    callbacks.yields = true;   // a dialog that has to show takes the window off, and it stays closed
    g_surface = SF::Show(root, kZOrder, SF::Input::Modal, callbacks);
    if (!SF::IsShown(g_surface)) {
        UE_LOGW("%s: the window could not be shown", kTag);
        SF::Hide(g_surface);
        g_surface = SF::Handle{};
        Forget();
        return;
    }
    g_open = true;
    Follow();
    WriteStatus();
    UE_LOGI("%s: open (%d tabs)", kTag, g_places);
}

void Close(const char* why) {
    if (!g_open) return;
    const SF::Handle surface = g_surface;
    g_surface = SF::Handle{};
    Forget();
    SF::Hide(surface);
    UE_LOGI("%s: closed (%s)", kTag, why);
}

bool IsOpen() { return g_open; }

bool HasContent() {
    namespace G = coop::permissions::grants;
    return coop::dev_gate::Allowed() || LG::Has(G::Projected::Cheats) || LG::Has(G::Projected::Freecam) ||
           DeveloperTab().Offered();
}

void Tick() {
    if (!g_open || g_current < 0 || !g_slots[g_current].built) return;
    g_slots[g_current].tab().Tick();
}

const ui::native_tabs::Tabs& DevStrip() { return g_tabs; }

const char* DevStripName(int place) {
    return g_open && place >= 0 && place < g_places ? g_slots[g_offered[place]].tab().Name() : nullptr;
}

const char* DevCurrent() { return g_open && g_current >= 0 ? g_slots[g_current].tab().Name() : nullptr; }

void* DevCloseButton() { return g_close; }

std::string DevStatus() { return g_status; }

void DevNoFollow(bool on) { g_noFollow = on; }

}  // namespace ui::host_tools::window
