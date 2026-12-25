// ui/server_browser_native.cpp -- the native server browser screen: built once per menu
// instance from game donors, attached to the menu's switcher, driven from the menu tick (ESC,
// the 5 s fetch). See ui/server_browser_native.h.

#include "ui/server_browser_native.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"       // a looked-up (UTF-8) label, widened for the native widgets
#include "ui/boot_warning_dialog.h"    // the loud failure surface for a donor that never appears
#include "ui/browser_input_screens.h"  // IsOpen: the screen whose hide this one waits for
#include "ui/server_browser_page.h"    // what its parts ask of it, installed on its first tick
#include "ui/native_screen.h"          // palette + widget primitives, shared with the host window
#include "ui/native_screen_footer.h"   // Back, the one footer's button
#include "ui/native_screen_page.h"     // the page latch the screens share
#include "ui/server_browser_actions.h"   // Join / Join by IP / Refresh, its own TU
#include "ui/server_browser_filter.h"    // the checkboxes of the include row
#include "ui/server_browser_panels.h"    // the status lines + the empty-list sentence
#include "ui/server_browser_rows.h"      // the list model -- order, search, includes, sort, the pick
#include "ui/server_browser_tabs.h"      // the master tabs above it
#include "ui/server_browser_table.h"     // the header and the rows the list draws
#include "ui/server_browser_pane.h"      // the right pane: About, Players, More info
#include "coop/net/master_slots.h"       // which master a switch landed on, for the notice
#include "coop/net/online_services.h"    // OnChange: the list follows the switch while on show
#include "coop/net/lobby_detail.h"       // the picked row's detail answers on a worker: its generation
#include "coop/net/lobby_find.h"         // Enter in the search box asks the master for a player's name
#include "ui/native_keys.h"              // Escape as window messages
#include "ui/native_text_field.h"        // TookEscapePress() -- a press a focused field took is the field's
#include "coop/dev/native_text_probe.h"   // the text-box ladder: which focus lets a native field take text?
#include "coop/dev/native_click_probe.h"   // the click probe: does a posted click reach our button and box?
#include "coop/dev/buildmark_drill.h"
#include "coop/dev/connwords_drill.h"  // dev drill: the connection words on the rows and the pane
#include "coop/dev/offline_drill.h"    // dev drill: the offline switch on the browser
#include "coop/dev/browser_state_drill.h"  // dev drill: the failed-read hold and the button block
#include "coop/dev/multiplayer_click_drill.h"  // dev drill: the red arm that leaves Back and the actions unbound
#include "ui/server_browser_selftest.h"  // the dev phase machine; ships dark
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace ui::server_browser_native {
namespace {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace sm = coop::session_manager;
namespace selftest = ui::server_browser_selftest;
namespace bsd = coop::dev::browser_state_drill;
namespace rows = ui::server_browser_rows;
namespace panels = ui::server_browser_panels;

using ue_wrap::FLinearColor;

// The window is the Settings shape (docs/votv-ui-style.md, Metrics): 900x700, fixed, measured in 1080p units, and nothing
// resizes it. From the window's top: the title band (52), the top strip (40), the body of the table, the list summary row (20),
// the include row (34) and the footer (64). The summary row is taken from the body, so the window keeps its size. Each height is explicit, not the VerticalBox's leftover slack: with a Fill slot the box allotted the
// ScrollBox more than the window had left, so the list overflowed upward and its first row drew clipped.
constexpr float kWindowW = 900.f;
constexpr float kWindowH = 700.f;
constexpr float kTitleH  = 52.f;
constexpr float kStripH  = 40.f;
constexpr float kSummaryH = 20.f;
constexpr float kIncludeH = 34.f;
constexpr float kFooterH = ui::native_screen::kFooterBandH;
// What is left of the window for the body: the shell's ring takes its width off both ends.
constexpr float kBodyH   = kWindowH - 2.f * ui::native_screen::kNativeRingPx - kTitleH - kStripH - kSummaryH - kIncludeH - kFooterH;
// The table's list under its 32 px header.
constexpr float kListH   = kBodyH - 32.f;
// The sides' inset, and the width of the search field's gap to the buttons round it.
constexpr float kInsetPx = 8.f;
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

// The browser's dev red arms: each a dev row, latched on first read, false with the row off. A red breaks only its own
// self-check and leaves the production path as it is: `browser_table_red` builds the sortable headers deaf,
// `browser_search_red` builds the search box without its change callback, `browser_pane_red` builds the pane's section headers
// deaf, `browser_include_red` leaves the include boxes' click unbound, `browser_dblclick_red` makes the list drop the
// double-click join alone, and `browser_scroll_red` makes the rows' list ignore the box's scroll event.
bool TableRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_table_red);
    return s;
}
bool SearchRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_search_red);
    return s;
}
bool PaneRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_pane_red);
    return s;
}
bool IncludeRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_include_red);
    return s;
}
bool DblclickRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_dblclick_red);
    return s;
}
bool ScrollRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_scroll_red);
    return s;
}

// State, game thread only unless marked.
void* g_menu     = nullptr;   // the ui_menu_C we built into (compared, never dereferenced)
void* g_switcher = nullptr;
void* g_root     = nullptr;   // our UUserWidget
ue_wrap::CachedObjRef g_rootRef;   // the same tree, for a caller that is not the menu's tick and may outlive the menu
void* g_scrimW   = nullptr;   // the full-screen scrim -- the thing that absorbs a stray click
void* g_backBtn  = nullptr;   // BACK, bottom left, the last row of the button band: the lowest widget of the window,
                              // what the fit probe measures
void* g_frame    = nullptr;   // the window's frame, what the fit probe measures against
// The vertical box under the title, the panel the dev probes add their widgets to: never the rows' list, whose
// one child is the list's own sizer.
void* g_column   = nullptr;
// Whether the window's column (the strip, the list, the band) fits the window.
NS::FitProbe g_fit("server_browser_native", kWindowH);

// ESC as window messages, primed on the first shown tick so a key already held cannot synthesise a
// close.
ui::native_keys::EscapeEdge g_esc;
// The browser's page in the menu's switcher: the latch, the page it came from, a held hide.
NS::PageOwner g_page("server_browser_native");

uint64_t g_lastRefreshMs = 0;
int      g_buildAttempts = 0;
int      g_builds        = 0;   // screens built so far, for BuildCount
bool     g_toldTheUser   = false;

// Cross-thread: the deferred open and close intents.
std::atomic<uint64_t> g_wantOpenMs{0};   // 0 = no intent
std::atomic<bool>     g_wantClose{false};
constexpr uint64_t kIntentTtlMs  = 20000;  // a join that never returns to a menu must expire
// The re-fetch cadence. It gates sm::Refresh, which spawns a detached thread and a TLS
// handshake per fetch, for a list that changes on the scale of a person deciding to host.
constexpr uint64_t kRefreshMs    = 5000;

// The model first, then the table and the lines under it: the table paints what the model says, and the status cell counts it.
// Join and Host follow whether the slot has a master and whether a row is picked.
void SyncRows() {
    rows::Update(false);
    ui::server_browser_table::Sync(false);
    ui::server_browser_pane::Sync();
    panels::Sync(true);
    ui::server_browser_actions::SyncEnabled();
}

// What the table, the pane, the status and the buttons show after the rows model changed under them.
void RepaintAfterRows() {
    ui::server_browser_table::Sync(false);
    ui::server_browser_pane::Sync();
    panels::Sync(true);
    ui::server_browser_actions::SyncEnabled();
}

// The player-name find: the text the player pressed Enter on (the hits belong to it and to nothing the box says later), and
// the generations of the detail cache and the find slot the screen last painted. Both answers land on a worker and nothing
// announces them to the game thread; the menu tick is the seam the list already reads its own generation at.
std::string g_findText;
uint64_t    g_detailGen = 0;
uint64_t    g_findGen   = 0;

// The find the model holds, as the slot holds it, while the box still says what was asked; nothing otherwise.
void SyncFind() {
    rows::SetFind(g_findText.empty() ? coop::net::lobby_find::Result{} : coop::net::lobby_find::CopyFind());
    RepaintAfterRows();
}

// The search box's own change, heard as the engine raises it (ui/native_text_field): the list narrows as the player types.
// The text is read from the box, never held: the pick the search leaves out is cleared by the model, and Join follows. Text
// other than the one a find was asked for drops its hits.
ui::native_text_field::Field* g_search = nullptr;
void OnSearchChanged(void* /*ctx*/) {
    if (!g_search) return;
    const std::string text = ui::native_text_field::Text(g_search);
    if (!g_findText.empty() && text != g_findText) {
        g_findText.clear();
        coop::net::lobby_find::ClearFind();
        rows::SetFind(coop::net::lobby_find::Result{});
    }
    rows::SetSearch(text);
    RepaintAfterRows();
}

// Enter in the search box: ask the chosen master which lobby has a player whose name holds the text. A text the find does not
// take (under 3 characters once trimmed) stays a server-name search, which the typing already did, and Enter says nothing.
// The same text again, while its find is out or answered, asks nothing: the hits held are the master's list of that moment,
// and a second ask could replace them with a refusal.
void OnSearchSubmit(void* /*ctx*/) {
    if (!g_search) return;
    namespace LF = coop::net::lobby_find;
    const std::string text = ui::native_text_field::Text(g_search);
    if (!LF::Askable(text)) return;
    if (text == g_findText) {
        const LF::State held = rows::FindState();
        if (held == LF::State::Ready || held == LF::State::Searching) return;
    }
    g_findText = text;
    coop::net::master_slots::SayIfOff("find");   // the search below fails on the empty address
    LF::Search(coop::net::master_slots::Selected().url, text);
    SyncFind();
}

// Binds Back's and the buttons' clicks, and drops them again (defined after Hide, which Back's click calls), and the rows' and
// the headers' click handlers, which the table is built with.
bool BindEvents();
void ReleaseScreen();
void OnRowClicked(int rank, bool doubled);
void OnHeaderClicked(void* button, void* params);
void OnPaneHeaderClicked(void* button, void* params);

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
            ui::boot_warning_dialog::Arm({
                L10N_MARK("Multivoid: the multiplayer screen could not be built."),
                L10N_MARK("A required menu element was not found in this game build "
                          "(ui_saveSlots.Image_0 / ui_settings.scrollboxRoot / "
                          "ui_saveSlots.button_back)."),
                L10N_MARK("This usually means the game updated and the mod needs a new release.")});
        }
        return false;
    }

    // The table's header takes the button body brush from the same button the buttons are styled from (inst_uiButton), before
    // the header is built.
    NS::SetCardBodyDonor(backDonor);

    // The shell (the switcher child, its widget tree, the scrim, the centred framed window, the title band) comes from the
    // shared kit. No X on the window: no native VOTV window has one, and MTA's frame X has no handler behind it
    // (CServerBrowser.cpp); Back and ESC close the screen. fillDonor stays required although the window authors its own frame:
    // it is the canary for a moved menu layout.
    NS::WindowShell shell;
    const std::wstring title = coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Join a game"));
    if (!NS::BuildWindowShell(switcher, kWindowW, kWindowH, title.c_str(), shell)) return false;
    void* root = shell.root;
    void* col  = shell.column;
    g_scrimW   = shell.scrim;
    g_frame    = shell.box;

    // One band of the window: a SizeBox of its height holding a HorizontalBox, inset from the window's sides.
    const auto band = [&](float heightPx, void*& row) -> bool {
        void* box = Spawn(L"SizeBox", col);
        row = box ? Spawn(L"HorizontalBox", box) : nullptr;
        if (!box || !row) return false;
        U::SetSizeBoxHeight(box, heightPx);
        U::SetContent(box, row);
        if (void* s = NS::AddVFill(col, box, 0.f, kFill, NS::kTop))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
        return true;
    };

    // The top strip: the master tabs, the search box, Refresh. The tabs sit on the list they choose, the way MTA's source tabs
    // sit on theirs.
    void* strip = nullptr;
    if (!band(kStripH, strip)) return false;
    if (!ui::server_browser_tabs::Build(strip, backDonor)) return false;
    // A build that failed after this point left its box in the field table: dropped before the next one is made.
    ui::native_text_field::Release(g_search);
    g_search = nullptr;
    ui::native_text_field::Field* search = ui::native_text_field::Create(
        strip, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Server name, or a player's name and Enter")).c_str(), 64,
        0.f);
    if (!search) return false;
    U::SetSizeBoxHeight(ui::native_text_field::Box(search), kStripH);   // the Settings search box is 40 high
    NS::SetHSlot(NS::SlotOf(ui::native_text_field::Box(search)), 1.f, kFill, NS::kCenter);
    if (!ui::server_browser_actions::BuildRefresh(strip, backDonor)) { ui::native_text_field::Release(search); return false; }
    g_search = search;
    // The red arm of the search self-check builds the box without its change callback (browser_search_red).
    if (!SearchRed()) ui::native_text_field::SetOnChange(search, &OnSearchChanged, nullptr);
    ui::native_text_field::SetOnSubmit(search, &OnSearchSubmit, nullptr);

    // The body: the table. Its header and its list have explicit heights (see the window's comment).
    void* bodyBox = Spawn(L"SizeBox", col);
    void* body    = bodyBox ? Spawn(L"HorizontalBox", bodyBox) : nullptr;
    void* tableCol = body ? Spawn(L"VerticalBox", body) : nullptr;
    if (!bodyBox || !body || !tableCol) return false;
    U::SetSizeBoxHeight(bodyBox, kBodyH);
    U::SetContent(bodyBox, body);
    if (void* s = NS::AddVFill(col, bodyBox, 0.f, kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
    NS::AddHFill(body, tableCol, 1.f, kFill, kFill);
    if (!ui::server_browser_table::Build(tableCol, backDonor, barDonor, kListH, &OnRowClicked,
                                         TableRed() ? nullptr : &OnHeaderClicked, ScrollRed()))
        return false;
    if (!panels::BuildListNotice(ui::server_browser_table::ListOverlay())) return false;
    if (!ui::server_browser_pane::Build(body, barDonor, kBodyH,
                                        PaneRed() ? nullptr : &OnPaneHeaderClicked))
        return false;

    // The list summary, a row of its own under the table: the count, its age, the cut. The status line is in the footer.
    void* summaryRow = nullptr;
    if (!band(kSummaryH, summaryRow)) return false;
    if (!panels::BuildSummary(summaryRow)) return false;

    // The include row: what the boxes leave out of the list.
    void* includeRow = nullptr;
    if (!band(kIncludeH, includeRow)) return false;
    void* includeLabel = NS::AddText(includeRow, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Include:")).c_str(), 14,
                                     kText, kJustLeft, 0.f);
    if (!includeLabel) return false;
    NS::SetHSlot(NS::SlotOf(includeLabel), 0.f, NS::kLeft, NS::kCenter);
    if (!ui::server_browser_filter::Build(includeRow)) return false;

    // The footer: Back at the left, the secondary action, the status slot, Join at the right edge.
    void* footer = nullptr;
    if (!band(kFooterH, footer)) return false;
    g_backBtn = NS::BuildFooterBack(footer, backDonor, coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Back")).c_str());
    if (!g_backBtn) return false;
    if (!ui::server_browser_actions::BuildFooter(footer, backDonor)) return false;

    // The last step that can fail before the screen is attached: a build abandoned after this point releases the rows.
    if (!BindEvents()) { ReleaseScreen(); return false; }

    g_root  = root;
    g_column = col;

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
    g_rootRef.Set(root);
    // The box says what the list is narrowed by, which the model kept if this screen replaces one built before.
    if (!rows::Search().empty()) ui::native_text_field::SetText(search, rows::Search());
    UE_LOGI("server_browser_native: screen built (root=%p table=%p) after %d attempt(s)",
            root, ui::server_browser_table::Panel(), g_buildAttempts + 1);
    return true;
}

// Wait: the switcher's index could not be read and no page is known to return to, so nothing was
// written; the caller keeps its open intent and asks again next tick.
NS::PageOwner::ShowResult Show() {
    const NS::PageOwner::ShowResult shown = g_page.Show(g_switcher, g_root != nullptr);
    if (shown != NS::PageOwner::ShowResult::Shown) return shown;
    g_esc.Reset();         // re-prime: an ESC held while the screen opens must not close it
    ui::native_keys::ResetNav();   // ...and the list keys pressed before it opened are not its
    ui::server_browser_table::OnShown();   // ...and the hover: a still pointer raises no event to re-ask
    ui::server_browser_tabs::Sync();
    ui::server_browser_filter::Sync();
    SyncRows();
    g_fit.Rearm();         // a fresh showing lays out again: measured on the next tick
    return shown;
}

void Hide(const char* why) {
    g_page.Hide(g_switcher, why);
    panels::OnHidden();   // a notice said once per showing says itself again at the next
}

// The online-services switch changed, delivered on the game thread through the config notifier. While the browser is on
// show, the list follows now: switched on, the chosen master is fetched at once; switched off, the list clears and the
// notice shows. Registered once, at the first menu tick.
void OnServicesChanged() {
    if (!g_page.Shown()) return;
    g_lastRefreshMs = ::GetTickCount64();
    sm::Refresh();
    SyncRows();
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

// A server row's own click, as the list reports it: the row it landed on is picked, and Join follows now. A second click
// on the same row within the double-click time joins it, as the button does. It acts only while the browser is on show, since a
// click delivered as it closed is stale.
void OnRowClicked(int rank, bool doubled) {
    if (!g_page.Shown()) return;
    const ui::server_browser_table::Click c = ui::server_browser_table::Pick(rank, doubled);
    if (c == ui::server_browser_table::Click::None) return;
    panels::Sync(true);
    ui::server_browser_pane::Sync();
    ui::server_browser_actions::SyncEnabled();   // Join waits for a picked row
    // The dblclick red arm drops the double-click recognition alone: the press still picks the row, and the second press joins nothing.
    if (c == ui::server_browser_table::Click::Double && !DblclickRed()) ui::server_browser_actions::Join();
}

// A sortable header's own click: the list sorts by that column. Acts only while the browser is on show.
void OnHeaderClicked(void* button, void* /*params*/) {
    if (!g_page.Shown() || !ui::server_browser_table::OnHeaderClicked(button)) return;
    panels::Sync(true);
}

// A pane section header's click: that section opens, the other folds. Acts only while the browser is on show.
void OnPaneHeaderClicked(void* button, void* /*params*/) {
    if (g_page.Shown()) ui::server_browser_pane::OnHeaderClicked(button);
}

// The build's last step before it attaches the screen: Back's click, the action bar's, the checkboxes' hover, and the tabs'
// and checkboxes' click. The multiplayer-click drill's red arm leaves Back and the action bar unbound and the include self-check's
// leaves the checkboxes' unbound, dev probes' switches on the production path. The rows are caught as the
// table is built, so theirs is decided there.
bool BindEvents() {
    if (coop::dev::multiplayer_click_drill::ActionsBindOff()) {
        UE_LOGW("server_browser_native: Back's click bind is switched off by browser_actions_bind_off");
    } else if (!g_backBtn || !ue_wrap::widget_click::BindClicked(g_backBtn, &OnBackClicked)) {
        return false;
    }
    if (!ui::server_browser_filter::BindHover()) return false;
    if (!ui::server_browser_tabs::BindClicked(&OnTabClicked)) return false;
    if (IncludeRed())
        UE_LOGW("server_browser_native: the include boxes' click bind is switched off by browser_include_red");
    else if (!ui::server_browser_filter::BindClicked(&OnFilterClicked))
        return false;
    return ui::server_browser_actions::BindEvents();
}

// The event rows of Back, the action bar, the tabs and the checkboxes, with their pointers: a row left in the table would
// keep answering for a widget that died with its menu.
void ReleaseScreen() {
    ue_wrap::widget_click::Unbind(g_backBtn);
    ui::server_browser_actions::Forget();
    ui::server_browser_tabs::Forget();
    ui::server_browser_filter::Forget();
    ui::server_browser_table::Forget();
    ui::server_browser_pane::Forget();
    ui::native_text_field::Release(g_search);   // the handle and its event entries; the tree goes with its menu or is removed
    g_search = nullptr;
}

// Everything held about a built screen, so that the next menu tick builds one. The rows model keeps what narrows the list.
void DropScreen() {
    ReleaseScreen();   // before the pointers go: their rows must not outlive the widgets
    g_rootRef.Reset();
    g_root = g_backBtn = g_scrimW = g_frame = g_column = nullptr;
    coop::dev::connwords_drill::OnMenuGone();
    coop::dev::offline_drill::OnMenuGone();
    coop::dev::buildmark_drill::OnBrowserGone();
    panels::Forget();
    g_page.ForgetMenu();
    g_buildAttempts = 0;
    g_toldTheUser = false;
}

}  // namespace

void Open() {
    g_wantOpenMs.store(::GetTickCount64(), std::memory_order_relaxed);
}

void Close() {
    g_wantOpenMs.store(0, std::memory_order_relaxed);
    // The hide touches the engine, so it runs on the game thread from OnMenuTick; this records the
    // request, so a caller on any thread (the join accept, a drill) may ask.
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

void OnLanguageChanged() {
    void* const root = g_rootRef.Get();
    if (!root) return;   // not built, or gone with its menu
    if (g_page.Shown()) Hide("the language changed");
    if (void* const parent = U::WidgetParent(root)) U::RemoveChild(parent, root);
    DropScreen();
}

void* BackButton() { return g_backBtn; }

int BuildCount() { return g_builds; }

// The three list questions are the list's; this screen forwards them so a caller holding this
// header need not learn a second one.
int HoveredRow() { return ui::server_browser_table::RowList().HoveredRank(); }
native_text_field::Field* SearchField() { return g_search; }
const char* SelectedRowId() { return rows::SelectedId(); }


void LogRowHitDiagnostics(int32_t i) { ui::server_browser_table::LogRowHitDiagnostics(i); }


void OnMenuTick(void* menu, void* switcher) {
    if (!menu || !switcher) return;
    g_switcher = switcher;
    static const bool installed = [] {
        ui::server_browser_page::Install({&Open, &Close, &CloseNow, &IsOpen});
        coop::net::online_services::OnChange(&OnServicesChanged);
        return true;
    }();
    (void)installed;

    // A new menu instance: the old widgets died with it, so rebuild.
    if (menu != g_menu) {
        g_menu = menu;
        DropScreen();
        rows::Forget();   // a new menu's search box is empty, and the list must not stay filtered by the old text
        g_findText.clear();   // nor by a find asked in the old box
        // The frame donor is a UImage owned by the old menu's ui_settings; kept across the rebuild,
        // CloneStyle would copy 0x88 bytes out of a destroyed widget.
        NS::ForgetBorderDonor();
        NS::ForgetCardBodyDonor();   // a UButton owned by the old menu's ui_saveSlots, as the border donor is
    }
    if (!g_root) {
        // The attempt is counted here: BuildScreen has a dozen other failing returns (the AddChild
        // failure among them, which clears g_root to force a rebuild), and counted only in its
        // missing-donor guard they retried at menu-tick rate with no backoff and never armed the
        // dialog.
        ++g_buildAttempts;
        if (!BuildScreen(switcher)) {
            // A failure that is no missing donor (a widget, a refused bind) is told and backed off the same way.
            if (g_buildAttempts >= 15 && !g_toldTheUser) {
                g_toldTheUser = true;
                UE_LOGE("server_browser_native: not built after %d attempts -- NOT building; the first error above "
                        "names what failed", g_buildAttempts);
                ui::boot_warning_dialog::Arm({
                    L10N_MARK("Multivoid: the multiplayer screen could not be built."),
                    L10N_MARK("This usually means the game updated and the mod needs a new release.")});
            }
            return;
        }
        ++g_builds;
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
    selftest::Tick(g_scrimW, ui::server_browser_table::Panel(), g_backBtn);

    // The native-text probe, dev-gated and latched, on the window's own column like the click probe.
    coop::dev::native_text_probe::Tick(g_column);
    // The click probe, dev-gated and latched, on the window's own column.
    coop::dev::native_click_probe::Tick(g_column);
    // The dev drill of the failed-read hold and the button block; off unless its row is set.
    bsd::Tick(menu, switcher, g_page.Shown());
    // The dev drill of the two checkboxes; off unless its row is set.
    // The dev drill of the connection words; off unless its row is set.
    coop::dev::connwords_drill::Tick(menu, g_page.Shown());
    // The dev drill of the offline switch; off unless its row is set.
    coop::dev::offline_drill::Tick(menu, g_page.Shown());
    // The browser arm of the build mark drill; off unless its row is set.
    coop::dev::buildmark_drill::TickBrowser(menu, g_page.Shown());

    // Reconcile in both directions: a sibling screen (or ESC reaching a stale widgetEnter, which
    // the game clears only on its own ESC path) can move ActiveWidgetIndex off ours, and then we
    // were closed, whoever did it; and if it comes back to ours we are on screen again, which is
    // how the input screens hand the browser back. A failed read of the index is no evidence of a
    // move (see the page owner), and a hide waiting on one takes the whole tick.
    switch (g_page.Tick(switcher, g_root != nullptr)) {
    case NS::PageOwner::Step::Closed:
        panels::OnHidden();   // a sibling screen closed it
        return;
    case NS::PageOwner::Step::Idle:
    case NS::PageOwner::Step::Held:
        return;
    case NS::PageOwner::Step::Revived:
        g_esc.Reset();         // the screen just became live: an ESC held across the revive must not close it
        ui::server_browser_table::OnShown();
        ui::server_browser_tabs::Sync();
        ui::server_browser_filter::Sync();
        g_fit.Rearm();
        break;
    case NS::PageOwner::Step::Live:
        break;
    }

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

    // The list's keys: Up and Down move the pick, Enter joins it. A focused search box has them for itself.
    {
        const int up = ui::native_keys::TakeNav(ui::native_keys::Nav::Up);
        const int down = ui::native_keys::TakeNav(ui::native_keys::Nav::Down);
        const int enter = ui::native_keys::TakeNav(ui::native_keys::Nav::Enter);
        // The search box's focus is a dispatch to the engine: asked only when a key arrived to act on.
        if ((up || down || enter) && (!g_search || !ui::native_text_field::Focused(g_search))) {
            if (down != up && rows::MovePick(down - up)) {
                ui::server_browser_table::RepaintPick();
                ui::server_browser_table::ScrollPickIntoView();
                ui::server_browser_pane::Sync();
                panels::Sync(true);
                ui::server_browser_actions::SyncEnabled();
            }
            if (enter > 0) ui::server_browser_actions::Join();
        }
    }

    // Every click of this screen is a real UButton's own event (BindEvents).
    g_fit.Tick(g_frame, g_backBtn, "tabs, list, band");   // after a showing only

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
    // The picked row's detail and the player find answer on a worker. Nothing announces an answer to the game thread, so this
    // reads each one's generation, as the list's is read above, and repaints only when it moved.
    if (const uint64_t gen = coop::net::lobby_detail::Generation(); gen != g_detailGen) {
        g_detailGen = gen;
        ui::server_browser_pane::Sync();
    }
    if (const uint64_t gen = coop::net::lobby_find::Generation(); gen != g_findGen) {
        g_findGen = gen;
        SyncFind();
    }

    // The panes carry two seconds counters, so they repaint on their own 1 Hz cadence between
    // fetches; a line writes only when its text changed.
    panels::Sync(false);
    ui::server_browser_actions::SyncSettings();   // the paint can raise or clear the off notice, which Open Settings follows
    ui::server_browser_pane::SyncAge();
}

}  // namespace ui::server_browser_native
