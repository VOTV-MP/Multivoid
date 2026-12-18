// ui/server_browser_native.cpp -- the native server browser screen: built once per menu
// instance from game donors, attached to the menu's switcher, driven from the menu tick (ESC,
// the release-edge click, the hover, the 5 s fetch). See ui/server_browser_native.h.

#include "ui/server_browser_native.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"       // a looked-up (UTF-8) label, widened for the native widgets
#include "ui/boot_warning_dialog.h"    // the loud failure surface for a donor that never appears
#include "ui/browser_input_screens.h"  // IsOpen: the screen whose hide this one waits for
#include "coop/input/input_owner.h"    // a click only counts while OUR window is foreground
#include "ui/native_screen.h"          // palette + widget primitives, shared with the host window
#include "ui/native_screen_page.h"     // the page latch the screens share
#include "ui/server_browser_actions.h"   // CONNECT / HOST / REFRESH, its own TU
#include "ui/server_browser_filter.h"    // the checkboxes beside Back
#include "ui/server_browser_grip.h"      // the window's size and its corner grip
#include "ui/server_browser_panels.h"    // the details panel + the black status pane
#include "ui/server_browser_rows.h"      // the LIST -- rows, identity, hover, selection
#include "ui/server_browser_tabs.h"      // the master tabs above it
#include "coop/net/master_slots.h"       // which master a switch landed on, for the notice
#include "ui/native_keys.h"              // Escape as window messages
#include "ui/native_text_field.h"        // TookEscapePress() -- a press a focused field took is the field's
#include "ui/native_pointer.h"            // the left button the release edge reads
#include "coop/dev/native_text_probe.h"   // the text-box ladder: which focus lets a native field take text?
#include "coop/dev/native_click_probe.h"   // the click probe: does a posted click reach our button and box?
#include "coop/dev/browser_filter_drill.h"  // dev drill: the two checkboxes
#include "coop/dev/browser_resize_drill.h"  // dev drill: the corner grip
#include "coop/dev/host_window_drill.h"     // dev drill: the hosting window
#include "coop/dev/browser_state_drill.h"  // dev drill: the failed-read hold and the button block
#include "coop/dev/multiplayer_click_drill.h"  // dev drill: the red arm that leaves Back and the actions unbound
#include "ui/server_browser_selftest.h"  // the dev phase machine; ships dark
#include "ui/server_browser_surface.h"   // the dev autoopen opens the way the button does
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace ui::server_browser_native {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace sm = coop::session_manager;
namespace selftest = ui::server_browser_selftest;
namespace bsd = coop::dev::browser_state_drill;
namespace rows = ui::server_browser_rows;
namespace panels = ui::server_browser_panels;
namespace grip = ui::server_browser_grip;

using ue_wrap::FLinearColor;

// Frame and spacing, from the native windows. The window's own size is ui/server_browser_grip's.
constexpr float kBorderPx = 2.f;
constexpr float kPadPx    = 6.f;
// The two body columns: the list is the subject; the panes hold prose and need enough to spell a
// sentence. The save browser this mirrors splits about 63/37. The panes keep the width that split
// gives them at kWindowW; a wider window widens the list, whose server names are what grows.
constexpr float kPanelsW = 354.f;
// The construction kit (alignment enums, palette, widget primitives) is ui/native_screen, shared
// with the hosting window; the names are re-bound so the call sites read unchanged.
namespace NS = ui::native_screen;
using NS::kFill;
using NS::kCenter;
using NS::kBottom;
using NS::kJustLeft;
using NS::kJustCenter;
using NS::SwitcherChild;
using NS::DonorField;
using NS::Spawn;
using NS::AddText;
using NS::AddFramedBox;
using NS::BuildButton;

// Only the window's colours; the row palette lives with the rows.
const FLinearColor kPanel  = NS::Panel();   // window fill
const FLinearColor kText   = NS::Text();    // the default: most text is white

// State, game thread only unless marked.
void* g_menu     = nullptr;   // the ui_menu_C we built into (compared, never dereferenced)
void* g_switcher = nullptr;
void* g_root     = nullptr;   // our UUserWidget
void* g_scrimW   = nullptr;   // the full-screen scrim -- the thing that absorbs a stray click
void* g_backBtn  = nullptr;   // BACK, bottom left, the lowest widget of the list's column
void* g_frame    = nullptr;   // the window's frame, what the fit probe measures against
// The vertical box under the title, the panel the dev probes add their widgets to: never the rows' list, whose
// children the rows code reads by index as lobby rows.
void* g_column   = nullptr;
// Whether the list's column (the master tabs, the list, the actions, Back) fits the window.
NS::FitProbe g_fit("server_browser_native", grip::kWindowH);
// LBUTTON edge state for the chrome poll, primed on Show so the release that opened the screen
// is not read as a click on whatever sits under the cursor.
bool  g_prevLmb   = false;
bool  g_lmbPrimed = false;

// ESC as window messages, primed on the first shown tick so a key already held cannot synthesise a
// close.
ui::native_keys::EscapeEdge g_esc;
// How long the dev autoopen waits after building before it shows the screen: long enough for
// the forced collection to run and for an unreferenced tree to be collected. About 60 menu
// ticks is half a second at this menu's frame rate; the browser scenario budgets 140.
constexpr int kAutoOpenDelayTicks = 60;
int g_autoOpenIn = 0;
// The browser's page in the menu's switcher: the latch, the page it came from, a held hide.
NS::PageOwner g_page("server_browser_native");

uint64_t g_lastRefreshMs = 0;
int      g_buildAttempts = 0;
bool     g_toldTheUser   = false;

// Cross-thread: the deferred open and close intents.
std::atomic<uint64_t> g_wantOpenMs{0};   // 0 = no intent
std::atomic<bool>     g_wantClose{false};
constexpr uint64_t kIntentTtlMs  = 20000;  // a join that never returns to a menu must expire
// The re-fetch cadence. It gates sm::Refresh, which spawns a detached thread and a TLS
// handshake per fetch, for a list that changes on the scale of a person deciding to host.
constexpr uint64_t kRefreshMs    = 5000;

// The list first, then the panes: the details panel resolves its subject against the rows this
// pass wrote. The status pane has a line each for the server count and a click's answer, so
// neither erases the other.
void SyncRows() {
    rows::Sync();
    panels::Sync(true);
    ui::server_browser_actions::SyncEnabled();   // Connect and Host follow whether the slot has a master
}

// Binds Back's and the action bar's clicks, and drops them again (defined after Hide, which Back's click calls).
bool BindEvents();
void ReleaseScreen();

// Builds the screen once per menu instance. Fail closed: a null donor means no build and a
// retry, never a default style (that fallback is the Roboto, centred, white bug); after enough
// attempts the player is told, since a silent forever-retry is the same defect one level
// quieter.
bool BuildScreen(void* switcher) {
    // Backed off once the player has been told: each attempt costs two SwitcherChild walks (an
    // engine alloc and a wstring per child) and three DonorField lookups that render a name per
    // property while climbing SuperStruct, at ~117 menu ticks a second, on the path a version
    // migration lands on. Once a second is plenty.
    if (g_toldTheUser) {
        static uint64_t sNextTryMs = 0;
        const uint64_t now = ::GetTickCount64();
        if (now < sNextTryMs) return false;
        sNextTryMs = now + 1000;
    }
    void* saveSlots = SwitcherChild(switcher, L"ui_saveSlots_C");
    void* settings  = SwitcherChild(switcher, L"ui_settings_C");
    void* fillDonor = DonorField(saveSlots, L"Image_0");
    void* barDonor  = DonorField(settings,  L"scrollboxRoot");
    // button_back is required rather than degrading to an unstyled button: its chrome is the way
    // out of the screen, and a missing donor means the build's layout moved.
    void* backDonor = DonorField(saveSlots, L"button_back");
    // The frame donor, not required: a missing bevel is cosmetic, while every donor above decides
    // whether the screen works. Set before any AddFramedBox call, and resolved once per menu
    // instance: DonorChild walks the whole GUObjectArray, and BuildScreen re-runs every menu tick
    // until the screen builds.
    if (!NS::BorderDonorResolved()) {
        if (void* borderDonor = NS::DonorChild(settings, L"image_border")) {
            // Only a non-null donor is published: one tick with `settings` momentarily unresolved
            // once overwrote a good donor with null for every sibling screen, for the whole menu
            // instance.
            NS::SetBorderDonor(borderDonor);
            // Logged once per menu instance (BorderDonorResolved latches it): with only the failure
            // logged, a run that never opened the browser looked like one that framed everything.
            UE_LOGI("server_browser_native: frame donor ui_settings.image_border resolved "
                    "(%p) -- windows get the game's own 9-slice bevel", borderDonor);
        } else if (!g_toldTheUser) {
            // WARN once, not per tick: every non-INFO line flushes synchronously, and this path
            // re-enters until the screen builds.
            UE_LOGW("server_browser_native: frame donor ui_settings.image_border NOT found -- "
                    "windows fall back to the flat border (cosmetic, not fatal)");
        }
    }
    if (!fillDonor || !barDonor || !backDonor) {
        // The caller counts the attempt (every failure path, not only this one); counting here too
        // would arm the dialog at 8 attempts instead of 15.
        if (g_buildAttempts >= 15 && !g_toldTheUser) {
            g_toldTheUser = true;
            UE_LOGE("server_browser_native: donors still absent after %d attempts "
                    "(ui_saveSlots_C.Image_0=%p ui_settings_C.scrollboxRoot=%p "
                    "ui_saveSlots_C.button_back=%p) -- NOT building",
                    g_buildAttempts, fillDonor, barDonor, backDonor);
            ui::boot_warning_dialog::Arm(
                "Multivoid: the multiplayer screen could not be built.\n"
                "A required menu element was not found in this game build "
                "(ui_saveSlots.Image_0 / ui_settings.scrollboxRoot / "
                "ui_saveSlots.button_back).\n"
                "This usually means the game updated and the mod needs a new release.");
        }
        return false;
    }

    // The shell (the switcher child, its widget tree, the scrim, the centred framed window, the
    // title strip) comes from the shared kit. No X on either window: no native VOTV window has one,
    // and MTA's frame X has no handler behind it (CServerBrowser.cpp); Back and ESC close the
    // screen. The title carries no build identity: the main menu shows the mod's pair top left, and
    // each server's pair is in the details panel. fillDonor stays required although the window
    // authors its own frame: it is the canary for a moved menu layout.
    grip::LoadSize();
    NS::WindowShell shell;
    if (!NS::BuildWindowShell(switcher, grip::Width(), grip::Height(),
                              coop::text::FromUtf8Lossy(l10n::T("Multivoid  -  Server Browser")).c_str(), shell))
        return false;
    void* root = shell.root;
    void* col  = shell.column;
    g_scrimW   = shell.scrim;
    g_frame    = shell.box;
    // The body, VOTV's own save-browser shape: the list on the left, what you picked top right, a
    // black status pane under it, the actions beneath the list, Back alone at the bottom left.
    void* body = Spawn(L"HorizontalBox", col);
    if (!body) return false;
    NS::AddVFill(col, body, 1.f, kFill, kFill);

    void* leftCol = Spawn(L"VerticalBox", body);
    if (!leftCol) return false;
    if (void* s = NS::AddHFill(body, leftCol, 1.f, kFill, kFill))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kPadPx, 0.f);

    // The master tabs sit on the list they choose, the way MTA's source tabs sit on theirs.
    if (!ui::server_browser_tabs::Build(leftCol)) return false;

    // The list wears its own frame, as in the game: on the native Keybinds window the list panel's
    // ring sits flush against the window's. The ScrollBox goes inside the framed overlay; the
    // SizeBox still bounds the height, so the row layout's allotment is unchanged.
    void* listBox = Spawn(L"SizeBox", leftCol);
    void* listOvl = listBox ? AddFramedBox(listBox, NS::Panel(), kBorderPx) : nullptr;
    void* list    = listOvl ? Spawn(L"ScrollBox", listOvl) : nullptr;
    if (!listBox || !listOvl || !list) return false;
    // The settings list's scrollbar treatment: a server list is the long-list case, and
    // ui_saveSlots' own ScrollBox sets no bar style. Nine brushes.
    U::CloneStyle(list, P::off::UScrollBox_WidgetBarStyle, barDonor,
                  P::off::UScrollBox_WidgetBarStyle, P::off::FScrollBarStyle_Size,
                  P::off::FScrollBarStyleBrushes, 9);
    if (void* s = U::AddChild(listOvl, list)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
        // Inset by the ring's rendered width (4 px), not by kBorderPx (the 2 px the flat fallback
        // insets its fill by): at 2 the rows' own outer band lands on the list ring's inner band
        // and doubles the light run at the list's edges.
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx,
                           NS::kNativeRingPx, NS::kNativeRingPx);
    }
    // The sentence a slot with no master shows over its empty list, in the list's own overlay.
    if (!panels::BuildListNotice(listOvl)) return false;
    U::SetContent(listBox, listOvl);
    NS::AddVFill(leftCol, listBox, 1.f, kFill, kFill);

    // The action grid, directly under the list it acts on.
    if (void* gridWrap = Spawn(L"VerticalBox", leftCol)) {
        if (void* s = NS::AddVFill(leftCol, gridWrap, 0.f, kFill, kBottom))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, kPadPx, 0.f, 0.f);
        if (!ui::server_browser_actions::Build(gridWrap, backDonor)) return false;
    } else {
        return false;
    }

    // Back alone at the bottom left, inside the left column: every native window with both puts
    // Back bottom left and its actions bottom right (Settings is Back | Reset all, Apply; the save
    // browser has Back alone). Inside the column rather than in a full-width footer, so the body is
    // the only thing between the title and the window's bottom edge and the status pane's Fill slot
    // runs all the way down with no dead band beside Back.
    if (void* footRow = Spawn(L"HorizontalBox", leftCol)) {
        // Sentence case: VOTV uppercases no button label anywhere.
        g_backBtn = BuildButton(footRow, backDonor, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Back")).c_str(),
                                ui::native_screen::kBtnFontPx);
        if (!g_backBtn) return false;
        NS::SetHSlot(NS::SlotOf(g_backBtn), 0.f, NS::kLeft, kCenter);
        // In Back's row, so the left column's height, which the list's height is reckoned from, does not move.
        if (!ui::server_browser_filter::Build(footRow)) return false;
        if (void* s = NS::AddVFill(leftCol, footRow, 0.f, NS::kLeft, kBottom))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, kPadPx, 0.f, 0.f);
    }

    // The panes' fixed width: a SizeBox in an Automatic slot, so the list's Fill takes the rest.
    void* rightBox = Spawn(L"SizeBox", body);
    void* rightCol = rightBox ? Spawn(L"VerticalBox", rightBox) : nullptr;
    if (!rightBox || !rightCol) return false;
    U::SetSizeBoxWidth(rightBox, kPanelsW);
    U::SetContent(rightBox, rightCol);
    NS::AddHFill(body, rightBox, 0.f, kFill, kFill);
    if (!panels::BuildDetails(rightCol)) return false;
    // Connect sits directly under the panel that describes what it joins; the other actions stay in
    // the grid beneath the list, since they do not depend on the chosen row.
    if (!ui::server_browser_actions::BuildConnect(rightCol, backDonor)) return false;
    if (!panels::BuildStatus(rightCol)) return false;
    // The last step that can fail before the screen is attached: a build abandoned after this point releases the rows.
    if (!BindEvents()) { ReleaseScreen(); return false; }

    grip::Build(shell.overlay, g_frame, listBox, g_scrimW, g_fit);

    g_root  = root;
    g_column = col;
    // The list goes to its owner, which also drops every row identity from the menu instance that
    // just died.
    rows::Attach(list);

    // Attached now, not at the first Show: nothing else references this tree, and attached lazily
    // it was an unreferenced UObject graph between the build and the player's first click, which
    // the garbage collector took; AddChild then returned null on a dead object, and before the
    // index was proven that switched to one of the game's own screens (MULTIPLAYER opened VOTV's
    // Stats panel), after it the button went dead. No lab run saw it because every scenario
    // auto-opens on the build tick. A switcher child is reachable from the menu, the reference
    // actually wanted; AddToRoot is the wrong tool.
    {
        void* slot = U::AddChild(g_switcher, g_root);
        g_page.SetOurIndex(U::IndexOfChild(g_switcher, g_root));
        if (g_page.OurIndex() < 0) {
            UE_LOGE("server_browser_native: built the server browser but could NOT place it in the menu switcher "
                    "(AddChild slot=%p, GetChildIndex=-1). The screen cannot be shown this "
                    "menu; it will be rebuilt on the next one.", slot);
            ue_wrap::log::Flush();
            ReleaseScreen();    // the orphaned tree's buttons answer for nothing
            g_root = nullptr;   // force a rebuild rather than keep an unreachable tree
            g_column = nullptr;
            return false;
        }
    }
    UE_LOGI("server_browser_native: screen built (root=%p list=%p) after %d attempt(s)",
            root, list, g_buildAttempts + 1);
    return true;
}

// Wait: the switcher's index could not be read and no page is known to return to, so nothing was
// written; the caller keeps its open intent and asks again next tick.
NS::PageOwner::ShowResult Show() {
    const NS::PageOwner::ShowResult shown = g_page.Show(g_switcher, g_root != nullptr);
    if (shown != NS::PageOwner::ShowResult::Shown) return shown;
    g_esc.Reset();         // re-prime: an ESC held while the screen opens must not close it
    g_lmbPrimed = false;   // ...and the same for the release that OPENED us
    rows::OnShown();       // ...and the hover, for the same reason: nothing else re-asks
    grip::OnShown();       // the window is held to the screen it is shown on
    ui::server_browser_tabs::Sync();
    ui::server_browser_filter::Sync();
    SyncRows();
    g_fit.Rearm();         // a fresh showing lays out again: measured on the next tick
    return shown;
}

void Hide(const char* why) {
    grip::EndDrag();   // a hide with the grip held ends the drag where it is, the size saved: no release will come to us
    g_page.Hide(g_switcher, why);
}

// Back's own click, caught as Slate completes it (ue_wrap/widget_click): delivered only to the window it happened in, so no
// foreground test is needed. It acts only while the browser is on show, since a click delivered as it closed is stale.
void OnBackClicked(void* button, void* /*params*/) {
    if (g_page.Shown() && button == g_backBtn) Hide("BACK");
}

// A master tab's own click, caught as Slate completes it: another master's list is fetched now, not at the next 5 s tick, and
// the emptied list and the panes repaint this tick, so the switch is visible at once. A click on the tab already chosen
// changes nothing. It acts only while the browser is on show, since a click delivered as it closed is stale.
void OnTabClicked(void* button, void* /*params*/) {
    if (!g_page.Shown() || !ui::server_browser_tabs::Choose(button)) return;
    g_lastRefreshMs = ::GetTickCount64();
    sm::Refresh();
    SyncRows();
    char notice[256];
    l10n::Fmt(notice, sizeof(notice), l10n::T("Showing the %s server list."),
              l10n::Tc("master tab", coop::net::master_slots::Selected().label.c_str()));
    panels::SetNotice(notice);
}

// A checkbox's own click, caught as Slate completes it: the list changes this tick, from the rows already fetched. It acts
// only while the browser is on show, since a click delivered as it closed is stale.
void OnFilterClicked(void* button, void* /*params*/) {
    if (g_page.Shown() && ui::server_browser_filter::Toggle(button)) SyncRows();
}

// The build's last step before it attaches the screen: Back's click, the action bar's, and the tabs' and checkboxes' hover and
// click. The multiplayer-click drill's red arm leaves Back and the action bar unbound and the browser-filter drill's leaves
// the tabs' and checkboxes' clicks unbound, dev probes' switches on the production path.
bool BindEvents() {
    if (coop::dev::multiplayer_click_drill::ActionsBindOff()) {
        UE_LOGW("server_browser_native: Back's click bind is switched off by browser_actions_bind_off");
    } else if (!g_backBtn || !ue_wrap::widget_click::BindClicked(g_backBtn, &OnBackClicked)) {
        return false;
    }
    if (!ui::server_browser_tabs::BindHover() || !ui::server_browser_filter::BindHover()) return false;
    if (coop::dev::browser_filter_drill::BindOff()) {
        UE_LOGW("server_browser_native: the tabs' and checkboxes' click bind is switched off by browser_filter_bind_off");
    } else if (!ui::server_browser_tabs::BindClicked(&OnTabClicked) ||
               !ui::server_browser_filter::BindClicked(&OnFilterClicked)) {
        return false;
    }
    return ui::server_browser_actions::BindEvents();
}

// The event rows of Back, the action bar, the tabs and the checkboxes, with their pointers: a row left in the table would
// keep answering for a widget that died with its menu.
void ReleaseScreen() {
    ue_wrap::widget_click::Unbind(g_backBtn);
    ui::server_browser_actions::Forget();
    ui::server_browser_tabs::Forget();
    ui::server_browser_filter::Forget();
}

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_native);
    return s;
}
bool AutoOpenArmed() {
    static const bool s =
        coop::config::ResolveFlag(::coop::config_registry::rows::browser_autoopen);
    return s && Armed();
}

}  // namespace

void Open() {
    g_wantOpenMs.store(::GetTickCount64(), std::memory_order_relaxed);
}

void Close() {
    g_wantOpenMs.store(0, std::memory_order_relaxed);
    // The hide touches the engine, so it runs on the game thread from OnMenuTick; this records the
    // request. Close is called from the ImGui picker and the harness, neither on the game thread.
    g_wantClose.store(true, std::memory_order_relaxed);
}

bool CloseNow() {
    // Enforced: it reaches ProcessEvent through SwitcherSetIndex, so off the game thread it
    // degrades to the deferred close rather than touching the engine.
    if (!ue_wrap::game_thread::IsGameThread()) {
        UE_LOGW("server_browser_native: CloseNow off the game thread -- deferring instead "
                "(it drives the switcher through ProcessEvent)");
        Close();
        return false;
    }
    g_wantOpenMs.store(0, std::memory_order_relaxed);
    g_wantClose.store(false, std::memory_order_relaxed);   // performed here, not deferred
    Hide("replaced by a sibling screen");
    return g_page.Holding();
}

bool IsOpen() { return g_page.Shown(); }

void* GripBox() { return grip::Box(); }

void* BackButton() { return g_backBtn; }

void ReloadWindowSize() { grip::Reload(); }

bool ReadWindow(WindowReading& out) {
    ue_wrap::FVector2D tl{}, sz{};
    if (!g_frame || grip::Width() < 1.f || !U::WidgetScreenRect(g_frame, tl, sz) || sz.X < 1.f) return false;
    out.w = grip::Width();
    out.h = grip::Height();
    out.pxPerUnit = sz.X / grip::Width();
    grip::MaxSize(out.maxW, out.maxH);
    out.dragging = grip::Dragging();
    out.dragSteps = grip::DragSteps();
    return true;
}

// The three list questions are the list's; this screen forwards them so a caller holding this
// header need not learn a second one.
int HoveredRow() { return rows::HoveredRow(); }
const char* SelectedRowId() { return rows::SelectedId(); }
bool SelectedRow(coop::net::lobby::LobbyRow& out) {
    return rows::Selected(out);
}

// The status pane owns the notice line; this stays as the entry point the actions call.
void SetNotice(const char* text) { panels::SetNotice(text); }

void LogRowHitDiagnostics(int32_t i) { rows::LogRowHitDiagnostics(i); }


void OnMenuTick(void* menu, void* switcher) {
    if (!Armed() || !menu || !switcher) return;
    g_switcher = switcher;

    // A new menu instance: the old widgets died with it, so rebuild.
    if (menu != g_menu) {
        g_menu = menu;
        g_root = nullptr;
        ReleaseScreen();   // before the pointers go: the widgets died with the menu, and their rows must not outlive it
        g_backBtn = nullptr; g_scrimW = nullptr; g_frame = nullptr; g_column = nullptr;
        grip::Forget();
        coop::dev::browser_filter_drill::OnMenuGone();   // a drill holding the pointer will get no more ticks
        coop::dev::host_window_drill::OnMenuGone();
        coop::dev::browser_resize_drill::OnMenuGone();
        panels::Forget();
        g_page.ForgetMenu(); g_buildAttempts = 0; g_toldTheUser = false;
        rows::Attach(nullptr);   // the panel died with the menu; drop it and the row ids
        // The frame donor is a UImage owned by the old menu's ui_settings; kept across the rebuild,
        // CloneStyle would copy 0x88 bytes out of a destroyed widget.
        NS::ForgetBorderDonor();
    }
    if (!g_root) {
        // The attempt is counted here: BuildScreen has a dozen other failing returns (the AddChild
        // failure among them, which clears g_root to force a rebuild), and counted only in its
        // missing-donor guard they retried at menu-tick rate with no backoff and never armed the
        // dialog.
        ++g_buildAttempts;
        if (!BuildScreen(switcher)) return;
        if (AutoOpenArmed()) {
            // The autoopen does not open on the build tick: opening in the same tick took a path no
            // player can take and hid the lazily-attached tree's collection for days, since opening
            // immediately left no gap for GC. The dev path walks the same shape a person does:
            // build, force a collection, let ticks pass, then open.
            UE_LOGW("server_browser_native: [dev] browser_autoopen=1 -- forcing a GC and "
                    "opening in %d ticks, so the lab walks the same build-then-click gap a "
                    "player does", kAutoOpenDelayTicks);
            E::ForceGarbageCollection();
            g_autoOpenIn = kAutoOpenDelayTicks;
        }
    }
    if (g_autoOpenIn > 0 && --g_autoOpenIn == 0) {
        // Through the surface, as the MULTIPLAYER button opens it: the requests that ride an open
        // (the update check, the thanks list) are then part of the lab's run too.
        ui::server_browser_surface::Open();
        selftest::Arm();
    }
    g_menu = menu;

    // The deferred intent is consumed here, inside a main-menu tick: a first-hand observation that
    // the menu is up, stronger than any memoised world reading, and it cannot fire over gameplay.
    if (g_wantClose.exchange(false, std::memory_order_relaxed)) Hide("requested");
    const uint64_t want = g_wantOpenMs.load(std::memory_order_relaxed);
    if (want) {
        const uint64_t age = ::GetTickCount64() - want;
        if (age > kIntentTtlMs) {
            g_wantOpenMs.store(0, std::memory_order_relaxed);
            UE_LOGW("server_browser_native: open intent EXPIRED after %llu ms without a main "
                    "menu -- dropped rather than left armed", static_cast<unsigned long long>(age));
        } else if (ui::browser_input_screens::IsOpen()) {
            // The screen this one replaces is still up (its hide is waiting on a read of the switcher): the
            // intent waits, with its own age still bounding it, or this screen would record that screen's
            // page as the one to return to and Back would walk into it.
        } else {
            g_wantOpenMs.store(0, std::memory_order_relaxed);
            // Wait: the page to return to is unknown, so the intent is kept (with its own age, which still
            // bounds it) and the show is asked again next tick.
            if (Show() == NS::PageOwner::ShowResult::Wait)
                NS::KeepIntent(g_wantOpenMs, want, uint64_t{0});
        }
    }

    // The self-check ticks whether or not the screen is shown: its last phases re-open the screen
    // after ESC closed it, and below the shown gate it would stop the moment its own ESC phase
    // succeeded.
    selftest::Tick(g_scrimW, rows::Panel(), g_backBtn);

    // The native-text probe, dev-gated and latched, on the window's own column like the click probe: the rows' list is
    // read by index by the rows code, which asks every child of it for a lobby row's parts.
    coop::dev::native_text_probe::Tick(g_column);
    // The click probe, dev-gated and latched, on the window's own column: a widget added to the rows' list is read by
    // the rows code as a lobby row (RowPartsAt asks it for its content and counts the answer's children).
    coop::dev::native_click_probe::Tick(g_column);
    // The dev drill of the failed-read hold and the button block; off unless its row is set.
    bsd::Tick(menu, switcher, g_page.Shown());
    // The dev drill of the two checkboxes; off unless its row is set.
    coop::dev::browser_filter_drill::Tick(menu, g_page.Shown());
    // The dev drill of the hosting window; off unless its row is set.
    coop::dev::host_window_drill::Tick(menu, g_page.Shown());
    // The dev drill of the corner grip; off unless its row is set.
    coop::dev::browser_resize_drill::Tick(menu, g_page.Shown());

    // Reconcile in both directions: a sibling screen (or ESC reaching a stale widgetEnter, which
    // the game clears only on its own ESC path) can move ActiveWidgetIndex off ours, and then we
    // were closed, whoever did it; and if it comes back to ours we are on screen again, which is
    // how the input screens hand the browser back. A failed read of the index is no evidence of a
    // move (see the page owner), and a hide waiting on one takes the whole tick.
    switch (g_page.Tick(switcher, g_root != nullptr)) {
    case NS::PageOwner::Step::Closed:
        grip::EndDrag();       // closed by a sibling with the grip held: the same end as our own hide
        return;
    case NS::PageOwner::Step::Idle:
    case NS::PageOwner::Step::Held:
        return;
    case NS::PageOwner::Step::Revived:
        g_esc.Reset();         // the screen just became live -- see either hosting window's
        g_lmbPrimed = false;   // BecameLive for why a revive owes these two
        rows::OnShown();
        grip::OnShown();
        ui::server_browser_tabs::Sync();
        ui::server_browser_filter::Sync();
        g_fit.Rearm();
        break;
    case NS::PageOwner::Step::Live:
        break;
    }

    grip::Tick();   // holds the window to the screen once it has a laid-out rect; latched, nothing after that

    // ESC closes the screen. The game's own ESC handler is a no-op at our index
    // (ui_menu_C::OnKeyDown casts widgetEnter and tests ActiveWidgetIndex == 0, and both fail
    // here), which is fine for ui_saveSlots with its button_back and stranded the player here.
    // The release edge of a press the window procedure saw (ui/native_keys), taken in this observer: no edit
    // to the input path. The key is not swallowed; the game's handler runs too, and the reconcile above sees
    // a navigation away. A press a focused text box took is that box's: one press never acts twice.
    {
        uint32_t press = 0;
        if (g_esc.Take(press) && !ui::native_text_field::TookEscapePress(press)) {
            Hide("ESC");
            return;
        }
    }

    // What is still polled on the LBUTTON edges: the grip's drag and the rows. Back, the action bar, the tabs and the
    // checkboxes are real UButtons and take their own clicks (BindEvents). A row is clicked on the release edge, so the
    // screen is never pulled out from under a control that never saw its release.
    {
        const bool down = ui::native_pointer::LeftDown();   // the OS button, or a drill's posted one
        if (!g_lmbPrimed) { g_lmbPrimed = true; g_prevLmb = down; }
        const bool releaseEdge = !down && g_prevLmb;
        const bool pressEdge   = down && !g_prevLmb;
        g_prevLmb = down;
        // A hand's click needs the window in front. A drill's held pointer (ui/native_pointer) is judged against the
        // held pointer instead: a rig runs its peers in background windows, and the drill must not take the foreground
        // from whoever is using the machine.
        const bool held = ui::native_pointer::Held();
        // A drag of the grip owns the button from its press to its release: the release is not a click on whatever the
        // cursor ends over. The rest of the tick (hover, the fetch timer, the repaint) waits out the drag: the browser pauses
        // them while the grip is held, as the game's own drags do, and a fetch that lands meanwhile paints at the release.
        if (grip::Dragging()) {
            grip::Follow(down);
            return;
        }
        if (pressEdge && (held || coop::input::input_owner::IsForeground()) && grip::TryPress()) return;
        if (releaseEdge && held && !coop::input::input_owner::IsForeground()) {
            static bool sSaid = false;
            if (!sSaid) {
                sSaid = true;
                UE_LOGI("server_browser_native: a held pointer (a drill's) bypasses the foreground-window gate "
                        "for this click; every other gate of a click holds");
            }
        }
        // A click on a hovered row selects it; the row is known from the hover pass, so this costs no dispatch. The details
        // panel repaints now rather than at the 1 Hz cadence: a pane that fills in a second later reads as a click that
        // did not register.
        if (releaseEdge && (held || coop::input::input_owner::IsForeground()) && rows::ClickSelect()) {
            panels::Sync(true);
            return;
        }
    }

    rows::UpdateHover();
    g_fit.Tick(g_frame, g_backBtn, "master tabs, list, actions, Back");   // after a showing only

    // Fetch on a timer, paint on an arrival: with paint coupled to the fetch tick a lobby that
    // arrived early was not drawn until the next fetch, and REFRESH showed "Refreshing..." over an
    // unchanged list. CopyRows returns a generation per completed fetch; the sibling window uses
    // the same shape.
    const uint64_t now = ::GetTickCount64();
    if (now - g_lastRefreshMs >= kRefreshMs) {
        g_lastRefreshMs = now;
        sm::Refresh();
    }
    if (sm::RowsGeneration() != rows::PaintedGeneration()) SyncRows();

    // The panes carry two seconds counters, so they repaint on their own 1 Hz cadence between
    // fetches; a line writes only when its text changed.
    panels::Sync(false);
}

}  // namespace ui::server_browser_native
