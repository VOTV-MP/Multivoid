// ui/host_window_native.cpp -- the hosting window, step one: the world (New game or a save) and
// the connection mode, handed to step two (host_session_settings) on Next. Built on
// ui/native_screen's kit and shaped after ui/server_browser_native, its sibling in the same
// switcher; a measured construction fact lives in the kit's header, not here. The right-hand
// detail panel (the chosen save, its screenshot, its backups) is ui/host_window_details, and the
// framed row both halves draw is ui/host_window_rows. See ui/host_window_native.h.

#include "ui/host_window_native.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_session_settings.h"   // step two, what Next opens
#include "coop/input/input_owner.h"
#include "ui/host_window_details.h"
#include "ui/host_window_rows.h"
#include "ui/host_window_rules.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/native_screen_page.h"
#include "ui/server_browser_native.h"   // CloseNow, the sibling hand-over
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/world/game_mode.h"

#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

namespace ui::host_window_native {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace sm = coop::session_manager;
namespace sb = ue_wrap::save_browser;
namespace HR = ui::host_window_rows;
namespace HD = ui::host_window_details;
namespace HU = ui::host_window_rules;

using ue_wrap::FLinearColor;
using HR::FramedRow;
using HR::kBorderPx;
using HR::SetText;

// Layout. The window holds two columns, the worlds on the left and the chosen world's details and
// the connection on the right; 1100 wide is what the save rows' three cells and the backup rows
// need to read without clipping mid-word, which reads as a rendering fault rather than a long name.
constexpr float kWindowW   = 1100.f;
constexpr float kWindowH   = 690.f;
constexpr float kRowH      = 48.f;
constexpr float kConnRowH  = 54.f;
constexpr float kPadPx     = 6.f;
constexpr float kLeftWeight  = 0.52f;
constexpr float kRightWeight = 0.48f;
// The list height is explicit, not the VerticalBox's leftover slack, and it is a minimum, not a
// budget: with every child Automatic the column asked for more than the window had and the footer
// was arranged past the bottom edge, Back and Host hanging outside the frame. The list's slot is
// Fill (its AddVFill below), so it absorbs the column's slack, this value is what the SizeBox asks
// for, and no sibling can be arranged off the frame at any font metric; the browser's column has
// always had that shape.
constexpr float kListMinH = 360.f;
// Bounds the whole sync loop, not only the display: a player with more saves sees the newest
// (save_browser sorts by last played), and the cap is stated.
constexpr int   kMaxSaveRows = 48;

const FLinearColor kPanel  = NS::Panel();
const FLinearColor kText   = NS::Text();
const FLinearColor kAccent = NS::Accent();
const FLinearColor kDim    = NS::Dim();
const FLinearColor kBad    = NS::Bad();

// The connection modes, the product wording fixed once; each line says what the choice costs the
// player.
struct ConnMode { const char* title; const char* detail; };
// Each description fits its card, a constraint on the writing: a card is a fixed-width two-line
// box, and a sentence longer than about 50 characters clips mid-word. Two modes, not
// three: LAN ONLY was never a third transport, it called the same StartLanDirect and bound the
// same all-interfaces socket, and what made it look separate was an accept filter doing the
// router's job (deleted) plus never listing, which is the server-list selector in step two (see
// coop/session/host_mode.h). The names say what the player must do and what it costs them.
constexpr ConnMode kConnModes[2] = {
    {L10N_MARK("AUTOMATIC  (recommended)"),
     L10N_MARK("We introduce you. Nothing to set up.")},
    {L10N_MARK("DIRECT  (you forward a port)"),
     L10N_MARK("Friends reach your PC. No server involved.")},
};

// State, game thread only unless marked.
void* g_menu     = nullptr;
void* g_switcher = nullptr;
void* g_root     = nullptr;
void* g_frame    = nullptr;   // the window's box, what the fit probe measures
void* g_scrimW   = nullptr;
void* g_list     = nullptr;   // UScrollBox of save rows
void* g_status   = nullptr;
// The status string last written to g_status, at module level and reset with the widget on the
// menu-instance edge (see the writer in OnMenuTick).
std::string g_lastStatus;
void* g_backBtn  = nullptr;
void* g_hostBtn  = nullptr;
// Sized from the table, never spelled again: as a literal beside a literal-sized table, every
// loop was a separate place to forget when the table shrank, and an over-run loop reads a null
// and silently draws nothing.
constexpr int kConnCount = static_cast<int>(sizeof(kConnModes) / sizeof(kConnModes[0]));
FramedRow g_connRows[kConnCount] = {};

// The window's page in the menu's switcher: the latch, the page it came from, a held hide.
NS::PageOwner g_page("host_window_native");
int     g_buildAttempts = 0;
NS::FitProbe g_fit("host_window_native", kWindowH);

// The chosen world by slot name; empty is New game, the default, since a fresh world is the only
// choice that always exists. Not an index: the list is sorted newest-first by last played and
// re-scanned on every Show, so an index chosen before a host, a quit and a reopen names a
// different world, and a wrong slot is a wrong save. The browser keys on lobbyId for the same
// reason.
std::wstring g_selectedSlot;
// The save whose version conflict the player has been warned about: a second Next on the same
// save launches it anyways, as the game's own slot menu offers. Choosing anything else drops it.
// The warning's text goes to the status line through that line's one writer (OnMenuTick), where it
// takes the place of the host status while it stands.
std::wstring g_conflictWarnedSlot;
std::string  g_conflictLine;
int  g_connMode     = 0;
int  g_hoverRow     = -2;   // -2 = nothing hovered; -1 = the New Game row; >=0 = a save
int  g_hoverConn    = -1;
int  g_visibleSaves = 0;         // rows actually SHOWN, never g_saveRows.size()
NS::HoverTracker g_hover;        // pointer + scroll + settling, shared shape with the browser

bool  g_prevLmb   = false;
bool  g_lmbPrimed = false;
bool  g_prevEsc   = false;
bool  g_escPrimed = false;
uint32_t g_clicksHandled = 0;   // release edges the chrome has read, for a drill that waits on its own click

std::vector<sb::SaveInfo> g_saves;
uint64_t g_savesRev = 0;
bool     g_synced   = false;   // g_saves holds a copy the rows were built from

// Cross-thread open and close intents, as the browser's.
std::atomic<uint64_t> g_wantOpenMs{0};
std::atomic<bool>     g_wantClose{false};
constexpr uint64_t kIntentTtlMs = 20000;

// Helpers: UTF-8 through coop/text, the one codec the sibling windows use.
std::wstring Widen(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }
std::string Narrow(const std::wstring& w) { return coop::text::ToUtf8(w); }

// Where the chosen world currently sits, or -1 for New game. Resolved by name, so a re-sort under an
// open window cannot move the selection to a different save, and resolved when the name or the list
// changes (ResolveSelected), not on every read: the reads are per tick, the scan is a wstring compare
// per save.
int g_selIdx = -1;
int SlotIndex() { return g_selIdx; }
void ResolveSelected() {
    g_selIdx = -1;
    if (g_selectedSlot.empty()) return;
    for (size_t i = 0; i < g_saves.size(); ++i)
        if (g_saves[i].slot == g_selectedSlot) { g_selIdx = static_cast<int>(i); return; }
}

// The save rows, parallel to g_saves. Index -1 is the New Game row, a permanent child that exists
// even when the scan found nothing, the first-run case.
FramedRow              g_newGameRow{};
std::vector<FramedRow> g_saveRows;

// A runtime repaint, so every write dispatches: the raw variants write a property UMG already
// baked into the Slate widget at attach and change nothing on screen (this window's hover
// highlight never drew that way); Raw is correct at build time only.
// One world row, `-1` the New Game row: a hover change repaints the rows it touched and no others.
void PaintWorldRow(int i) {
    if (i == -1) {
        HR::PaintRow(g_newGameRow, g_selectedSlot.empty(), g_hoverRow == -1, false, /*accentA=*/true);
        return;
    }
    if (i < 0 || i >= g_visibleSaves || i >= static_cast<int>(g_saveRows.size())) return;
    HR::PaintRow(g_saveRows[static_cast<size_t>(i)], SlotIndex() == i, g_hoverRow == i,
                 i < static_cast<int>(g_saves.size()) && g_saves[static_cast<size_t>(i)].versionConflict);
}

void PaintConnRow(int i) {
    if (i >= 0 && i < kConnCount) HR::PaintRow(g_connRows[i], g_connMode == i, g_hoverConn == i);
}

// Every row: for a new list or a new choice, which change what several rows show.
void RepaintAll() {
    PaintWorldRow(-1);
    for (int i = 0; i < g_visibleSaves; ++i) PaintWorldRow(i);
    HD::Repaint();
    HU::Repaint();
    for (int i = 0; i < kConnCount; ++i) PaintConnRow(i);
}

// The detail panel for the chosen world, and the rules of the save Next would host. A change of
// panel moves the footer, so the fit probe measures again.
void SyncDetails() {
    const int sel = SlotIndex();
    const sb::SaveInfo* save = sel < 0 ? nullptr : &g_saves[static_cast<size_t>(sel)];
    if (HD::Sync(save)) g_fit.MarkDirty();
    HU::Sync(save ? HD::Target(*save) : nullptr);
}

// Choosing another world answers a version warning with "return": the warning and its line go.
void DropConflictWarning() {
    g_conflictWarnedSlot.clear();
    g_conflictLine.clear();
}

}  // namespace

namespace {

bool BuildScreen(void* switcher) {
    void* saveSlots = NS::SwitcherChild(switcher, L"ui_saveSlots_C");
    void* backDonor = NS::DonorField(saveSlots, L"button_back");
    if (!backDonor) {
        // Fail closed and retry: a missing donor means the build's layout moved. The browser owns
        // the player-facing alarm for that; this screen is reached through it, and a second dialog
        // would stack.
        if (++g_buildAttempts == 15)
            UE_LOGE("host_window_native: ui_saveSlots_C.button_back absent after %d "
                    "attempts -- NOT building", g_buildAttempts);
        return false;
    }
    HD::Forget();   // a retry builds the panels afresh
    HU::Forget();

    // The shell (the switcher child, the widget tree, the scrim, the centred framed window, the
    // title strip) from the shared kit. No X: the exits are Back and ESC.
    NS::WindowShell shell;
    if (!NS::BuildWindowShell(switcher, kWindowW, kWindowH,
                              HR::Wide(l10n::T("Multivoid  -  Host Game")).c_str(), shell))
        return false;
    void* root = shell.root;
    void* col  = shell.column;
    g_frame    = shell.box;
    g_scrimW   = shell.scrim;

    void* body = NS::Spawn(L"HorizontalBox", col);
    if (!body) return false;
    NS::AddVFill(col, body, 1.f, NS::kFill, NS::kFill);

    // Left column: New game, then the framed list of saves.
    void* leftCol = NS::Spawn(L"VerticalBox", body);
    if (!leftCol) return false;
    if (void* s = NS::AddHFill(body, leftCol, kLeftWeight, NS::kFill, NS::kFill))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 8.f, 0.f);

    NS::AddText(leftCol, HR::Wide(l10n::T("WORLD")).c_str(), 16, kAccent, NS::kJustLeft, 0.f);
    g_newGameRow = HR::BuildFramedRow(leftCol, kRowH, 0.48f, 0.52f, 0.f, 18, 14,
                                      NS::kJustRight, 4.f);
    if (!g_newGameRow.box) return false;
    SetText(g_newGameRow.a, HR::Wide(l10n::T("+  New game")), kAccent);
    SetText(g_newGameRow.b, HR::Wide(l10n::T("Create fresh world")), kDim);

    void* listBox = NS::Spawn(L"SizeBox", leftCol);
    void* listOvl = listBox ? NS::AddFramedBox(listBox, kPanel, kBorderPx) : nullptr;
    g_list = listOvl ? NS::Spawn(L"ScrollBox", listOvl) : nullptr;
    if (!listBox || !listOvl || !g_list) return false;
    U::SetSizeBoxHeight(listBox, kListMinH);
    if (void* s = U::AddChild(listOvl, g_list)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx);
    }
    U::SetContent(listBox, listOvl);
    // The one Fill child in this column, which makes the window structurally safe rather than
    // arithmetically lucky: with every child Automatic the column was a fixed stack, and the moment
    // a desired size grew past the budget the footer was arranged outside the window and its
    // buttons became unclickable. With the list absorbing the slack, kListMinH is a desired minimum.
    NS::AddVFill(leftCol, listBox, 1.f, NS::kFill, NS::kFill);

    // Right column: the chosen world's details, then the connection.
    void* rightCol = NS::Spawn(L"VerticalBox", body);
    if (!rightCol) return false;
    NS::AddHFill(body, rightCol, kRightWeight, NS::kFill, NS::kFill);

    void* detailFrame = NS::AddFramedBox(rightCol, kPanel, kBorderPx);
    void* detailCol   = detailFrame ? NS::Spawn(L"VerticalBox", detailFrame) : nullptr;
    if (!detailFrame || !detailCol) return false;
    if (void* s = U::AddChild(detailFrame, detailCol)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    if (void* s = NS::AddVFill(rightCol, detailFrame, 1.f, NS::kFill, NS::kFill))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 6.f);
    // The tabs, the rules panel, and the overview column the details fill.
    void* overview = HU::Build(detailCol);
    if (!overview || !HD::Build(overview)) return false;

    // Bottom right: the connection, two stacked-line cards.
    void* connFrame = NS::AddFramedBox(rightCol, kPanel, kBorderPx);
    void* connCol   = connFrame ? NS::Spawn(L"VerticalBox", connFrame) : nullptr;
    if (!connFrame || !connCol) return false;
    if (void* s = U::AddChild(connFrame, connCol)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    NS::AddVFill(rightCol, connFrame, 0.f, NS::kFill, NS::kBottom);
    NS::AddText(connCol, HR::Wide(l10n::T("CONNECTION")).c_str(), 16, kAccent, NS::kJustLeft, 0.f);
    for (int i = 0; i < kConnCount; ++i) {
        g_connRows[i] = HR::BuildStackedCard(connCol, kConnRowH, i == 0 ? 4.f : 0.f);
        if (!g_connRows[i].box) return false;
        SetText(g_connRows[i].a, HR::Wide(l10n::T(kConnModes[i].title)),  kText);
        SetText(g_connRows[i].b, HR::Wide(l10n::T(kConnModes[i].detail)), kDim);
    }

    // The footer: Back at the left, Next at the right, the status between, and no bordered strip
    // around them (a framed bar level with the window's own frame read as a second window edge;
    // VOTV frames content, never a row of buttons). Bottom left is the way out and bottom right the
    // commit in every native window that has both.
    if (void* footRow = NS::Spawn(L"HorizontalBox", col)) {
        // Sentence case: VOTV uppercases no button label anywhere.
        g_backBtn = NS::BuildButton(footRow, backDonor, HR::Wide(l10n::T("Back")).c_str(),
                                    NS::kBtnFontPx);
        g_status  = NS::AddText(footRow, L"", 16, kText, NS::kJustCenter, 1.f);
        // "Next", not "Host": this window no longer hosts, and a label promising the last step
        // while a second one follows is a lie the player notices at once.
        g_hostBtn = NS::BuildButton(footRow, backDonor, HR::Wide(l10n::T("Next")).c_str(),
                                    NS::kBtnFontPx);
        if (!g_backBtn || !g_hostBtn) return false;
        // The status text carries all the fill weight, so it takes the slack and pushes the two
        // buttons to the ends.
        NS::SetHSlot(NS::SlotOf(g_backBtn), 0.f, NS::kLeft,  NS::kCenter);
        NS::SetHSlot(NS::SlotOf(g_hostBtn), 0.f, NS::kRight, NS::kCenter);
        if (void* s = NS::AddVFill(col, footRow, 0.f, NS::kFill, NS::kBottom))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, kPadPx, 0.f, 0.f);
    }

    g_root = root;

    // Attached now, not at the first Show: nothing else references this tree, and attached lazily
    // it was an unreferenced UObject graph between the build and the player's first click, which
    // the garbage collector took (AddChild then returned null on a dead object; before the index
    // was proven that switched to one of the game's own screens, after it the button went dead). No
    // lab run saw it because every scenario auto-opens on the build tick. A switcher child is
    // reachable from the menu, the reference actually wanted; AddToRoot is the wrong tool.
    {
        void* slot = U::AddChild(g_switcher, g_root);
        g_page.SetOurIndex(U::IndexOfChild(g_switcher, g_root));
        if (g_page.OurIndex() < 0) {
            UE_LOGE("host_window_native: built the hosting window but could NOT place it in the menu switcher "
                    "(AddChild slot=%p, GetChildIndex=-1). The screen cannot be shown this "
                    "menu; it will be rebuilt on the next one.", slot);
            ue_wrap::log::Flush();
            g_root = nullptr;   // force a rebuild rather than keep an unreachable tree
            return false;
        }
    }
    UE_LOGI("host_window_native: screen built (root=%p list=%p) after %d attempt(s)",
            root, g_list, g_buildAttempts + 1);
    return true;
}

void SyncSaves() {
    // The list is copied only when a scan has landed since the last copy: the menu ticks at about
    // 117 Hz, and a copy is every save's strings and its backups'. The latch is `g_synced` as well as
    // the revision, so a window with no saves at all (the first-run case) does not sync on every tick.
    if (g_synced && sb::Revision() == g_savesRev) return;
    g_savesRev = sb::CopySaves(g_saves);
    g_synced   = true;
    ResolveSelected();

    const int want = static_cast<int>(g_saves.size()) > kMaxSaveRows
                         ? kMaxSaveRows : static_cast<int>(g_saves.size());
    // What the hover walk may consider: the row vector is a high-water mark (rows are grown and
    // collapsed, never removed) and a collapsed widget keeps the rect it last painted with, so the
    // vector size let a click under the live rows hover a row not on screen.
    g_visibleSaves = want;
    while (static_cast<int>(g_saveRows.size()) < want)
        g_saveRows.push_back(HR::BuildFramedRow(g_list, kRowH, 0.44f, 0.34f, 0.22f, 17, 14,
                                                NS::kJustRight, NS::kListGapPx));
    for (int i = 0; i < static_cast<int>(g_saveRows.size()); ++i) {
        const bool live = i < want;
        const FramedRow& row = g_saveRows[static_cast<size_t>(i)];
        if (!row.box) continue;
        E::SetWidgetVisibility(row.box, live ? 0 : 1);   // Visible / Collapsed
        if (!live) continue;
        const sb::SaveInfo& s = g_saves[static_cast<size_t>(i)];
        SetText(row.a, s.displayName.empty() ? s.slot : s.displayName, kText);
        // The save's mode, and how many backups sit under it.
        char line[96];
        std::wstring mid = s.modeLabel;
        if (!s.backups.empty()) {
            l10n::Fmt(line, sizeof(line), l10n::T("  (+%llu bkp)"),
                      static_cast<unsigned long long>(s.backups.size()));
            mid += HR::Wide(line);
        }
        SetText(row.b, mid, kDim);
        // A save of another game version says so in its row, before the player commits to it.
        l10n::Fmt(line, sizeof(line), l10n::T("day %d"), s.day);
        const std::wstring day = HR::Wide(line);
        if (s.versionConflict)
            SetText(row.c, day + L"  " + (s.version.empty() ? HR::Wide(l10n::T("unk!")) : s.version), kBad);
        else
            SetText(row.c, day, kDim);
    }
    // Nothing to repair: the selection is a slot name, so a re-sort, a shrink and a rescan leave it
    // on the same world, or on none if that save is gone.

    SyncDetails();
    RepaintAll();
}

void UpdateHover() {
    // The tracker, not a cursor delta of our own: a pointer-only gate over a scrollable list let a
    // wheel turn slide a different world under a still pointer while the stored index, which is
    // what Next loads, stayed put; the browser had the same gate and its fix was not carried
    // across. The tracker also supplies the settling pass Slate's one-tick-late hover needs. The
    // backup list has its own, for the same reason.
    const bool saveChosen = SlotIndex() >= 0 && !HU::Shown();   // the rules tab hides the backups
    const bool savesMoved = g_hover.Poll(g_list, g_visibleSaves);
    const bool backupsMoved = HD::PollHover(saveChosen);
    const bool rulesMoved = HU::PollHover();
    if (!savesMoved && !backupsMoved && !rulesMoved) return;

    const int prevRow = g_hoverRow, prevConn = g_hoverConn;
    g_hoverRow  = -2;
    g_hoverConn = -1;
    // New Game and the connection cards sit outside the ScrollBox, and the save rows inside it,
    // where IsHovered reads 0 on a Visible row image whose rect contains the cursor; left to Slate,
    // the world list could not be clicked at all. One cursor resolve for the whole sweep:
    // CursorOverWidget re-resolves per widget, and its expensive half is an uncached
    // FindObjectByClass walk, so the new-game row plus each connection card cost one walk each per
    // evaluated tick.
    long hx = 0, hy = 0;
    // Falls through to the repaint on failure: the hover state was already cleared above, and an
    // early return left the last highlighted row lit permanently.
    const bool resolved = NS::CursorInWidgetSpace(hx, hy);
    if (resolved) {
        if (g_newGameRow.box && NS::WidgetContains(g_newGameRow.box, hx, hy)) g_hoverRow = -1;
        if (g_hoverRow == -2 && g_hover.Index() >= 0) g_hoverRow = g_hover.Index();
        for (int i = 0; i < kConnCount; ++i)
            if (g_connRows[i].box && NS::WidgetContains(g_connRows[i].box, hx, hy)) { g_hoverConn = i; break; }
    }
    const int prevBackup = HD::Hovered();
    const bool backupChanged = HD::ResolveHover(resolved && saveChosen);
    HU::ResolveHover(resolved, hx, hy);
    // Only the rows the pointer left and entered: -2 is no row, -1 the New Game row.
    if (g_hoverRow != prevRow) {
        if (prevRow >= -1) PaintWorldRow(prevRow);
        if (g_hoverRow >= -1) PaintWorldRow(g_hoverRow);
    }
    if (g_hoverConn != prevConn) { PaintConnRow(prevConn); PaintConnRow(g_hoverConn); }
    if (backupChanged) { HD::RepaintRow(prevBackup); HD::RepaintRow(HD::Hovered()); }
}

// Next hands the two choices made here to step two, which owns the host call: a hosting path here
// as well would be two host actions.
void DoNext() {
    sm::SaveChoice c;
    const int sel = SlotIndex();
    if (sel < 0) {
        c.newGame = true;
        // A literal nobody typed (SaveChoice::nameIsDerived): without the flag the second New Game
        // hosted from here died on "slot already exists".
        c.newName       = "Coop";
        c.nameIsDerived = true;
        // Story, as on the other host surface: a NEW game in any other mode needs the native map
        // picker (cbox_sboxLevel), which this window does not carry. Hosting an EXISTING save of
        // any mode works, and the joiner then comes up in it.
        c.mode    = ue_wrap::game_mode::kStory;
        HU::FillChoice(nullptr, c);
    } else {
        // The save, or the backup chosen under it: what the details panel shows is what is hosted.
        const sb::SaveInfo& save = *HD::Target(g_saves[static_cast<size_t>(sel)]);
        // The game's own slot menu stops on a save of another version with "Conflict version!", the
        // two versions, and the choice to launch anyways or return. Here the first Next is the stop
        // and says so; a second Next on the same save is "launch anyways", and choosing any other
        // world is "return".
        if (save.versionConflict && g_conflictWarnedSlot != save.slot) {
            g_conflictWarnedSlot = save.slot;
            // Short on purpose: the footer's middle cell holds about sixty characters at this size,
            // and a longer line is clipped at both ends.
            char warn[200];
            l10n::Fmt(warn, sizeof(warn), l10n::T("Conflict version! %1$s, game %2$s. Next again to launch."),
                      save.version.empty() ? l10n::T("unknown") : Narrow(save.version).c_str(),
                      Narrow(sb::GameVersion()).c_str());
            g_conflictLine = warn;
            UE_LOGI("host_window_native: NEXT held -- save '%ls' is version '%ls', the game is '%ls'",
                    save.slot.c_str(), save.version.c_str(), sb::GameVersion().c_str());
            return;
        }
        c.newGame = false;
        c.slot    = Narrow(save.slot);
        HU::FillChoice(&save, c);
    }
    DropConflictWarning();
    // The name, derived rather than typed: the browser lists servers by name and "<nick>'s game"
    // tells another player who is hosting. Resolved at the moment the player commits to a world, so
    // the two halves of one decision travel together.
    const std::string name = sm::Nickname().empty() ? "Multivoid game"
                                                    : sm::Nickname() + "'s game";
    UE_LOGI("host_window_native: NEXT -- world=%s conn=%d name='%s' rules=%zu",
            c.newGame ? "<new game>" : c.slot.c_str(), g_connMode, name.c_str(), c.gameRules.size());
    ui::host_session_settings::Open(c, name, g_connMode);
}

NS::PageOwner::ShowResult Show();
void Hide(const char* why);

void PollChrome() {
    // A hand's click needs the window in front. A drill's held pointer (ui/native_pointer) is judged against the held
    // pointer instead: a rig runs its peers in background windows, and the drill must not take the foreground from
    // whoever is using the machine.
    if (!ui::native_pointer::Held() && !coop::input::input_owner::IsForeground()) return;

    // The key is the physical one, whichever window is in front: under a drill's held pointer the window may be in the
    // background, and an Escape pressed in another application is not this window's.
    const bool escReadable = !ui::native_pointer::Held() || coop::input::input_owner::IsForeground();
    const bool esc = escReadable && (::GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if (!g_escPrimed) { g_escPrimed = !esc; g_prevEsc = esc; }
    else if (g_prevEsc && !esc) { g_prevEsc = esc; Hide("ESC"); return; }
    else g_prevEsc = esc;

    const bool lmb = ui::native_pointer::LeftDown();   // the OS button, or a drill's posted one
    if (!g_lmbPrimed) { g_lmbPrimed = !lmb; g_prevLmb = lmb; return; }
    const bool released = g_prevLmb && !lmb;
    g_prevLmb = lmb;
    if (!released) return;
    ++g_clicksHandled;

    // Two mechanisms for two kinds of widget: a real UButton answers IsHovered (or, under a drill's held pointer,
    // the geometry it is judged by), a hand-built UImage does not, and unifying both on geometry turned a passing
    // close into a failing one.
    if (g_backBtn  && NS::ButtonHovered(g_backBtn))  { Hide("BACK"); return; }
    if (g_hostBtn  && NS::ButtonHovered(g_hostBtn))  { DoNext(); return; }

    long hx = 0, hy = 0;
    if (!NS::CursorInWidgetSpace(hx, hy)) return;
    const HU::Click rulesClick = HU::HandleClick(hx, hy);   // the tabs and the rules list
    if (rulesClick != HU::Click::None) { if (rulesClick == HU::Click::Relayout) g_fit.MarkDirty(); return; }
    for (int i = 0; i < kConnCount; ++i)
        if (g_connRows[i].box && NS::WidgetContains(g_connRows[i].box, hx, hy)) {
            g_connMode = i; RepaintAll(); return;
        }
    if (g_newGameRow.box && NS::WidgetContains(g_newGameRow.box, hx, hy)) {
        g_selectedSlot.clear(); ResolveSelected(); HD::SelectionChanged(); DropConflictWarning();
        SyncDetails(); RepaintAll(); return;
    }
    // The row under the cursor is known from the hover pass (geometry, for the reason recorded
    // there); re-deriving it here would be a second implementation that could disagree. Bounded by
    // the saves, not by the row widgets: a hover index outside them is a collapsed row and selects
    // nothing, so this branch is not the fall-through for every click that hits no control.
    if (g_hoverRow >= 0 && g_hoverRow < static_cast<int>(g_saves.size())) {
        const std::wstring& clicked = g_saves[static_cast<size_t>(g_hoverRow)].slot;
        if (clicked != g_selectedSlot) {
            g_selectedSlot = clicked;
            ResolveSelected();
            HD::SelectionChanged();
            DropConflictWarning();
            SyncDetails();
            RepaintAll();
        }
        return;
    }
    // A backup of the chosen save: what Next will host, and the details panel follows it.
    const int sel = SlotIndex();
    if (sel >= 0 && HD::HandleClick(g_saves[static_cast<size_t>(sel)])) {
        HU::Sync(HD::Target(g_saves[static_cast<size_t>(sel)]));
        DropConflictWarning();
        g_fit.MarkDirty();
        RepaintAll();
    }
}

// Everything that must be true the moment the screen becomes live, with one owner because there
// are two ways it happens: Show, and the reconcile that revives it when the switcher index comes
// back. The revive once skipped these: the browser closes on the ESC press edge and this window
// on the release, so one keypress closed the browser, revived this window with a stale primed
// flag, and the release closed this one too. The content resets stay in Show: re-reading the ini
// or clearing the status on a revive would wipe a half-typed password and erase the host-failure
// line this window exists to display.
void BecameLive() {
    g_hover.Reset();
    HD::BecameLive();
    HU::BecameLive();
    g_hoverRow  = -2;
    g_hoverConn = -1;
    g_escPrimed = false;
    g_lmbPrimed = false;
}

// Wait: the switcher's index could not be read and no page is known to return to, so nothing was
// written; the caller keeps its open intent and asks again next tick.
NS::PageOwner::ShowResult Show() {
    const NS::PageOwner::ShowResult shown = g_page.Show(g_switcher, g_root != nullptr);
    if (shown != NS::PageOwner::ShowResult::Shown) return shown;
    // The old hover is forgotten: reopening does not move the pointer, and the click path reads the
    // index, so a click on inert chrome would select the row the cursor was left over minutes ago.
    BecameLive();
    sb::RefreshAsync();          // the list is stale by definition between openings
    SyncSaves();
    DropConflictWarning();       // a warning belongs to one opening
    g_fit.Rearm();               // a fresh showing lays out again: measured on the next tick
    // The status is written by the one edge-gated writer in OnMenuTick, on this same tick; a second
    // writer here needed a second cache, and two caches for one widget is what once left the line
    // permanently blank.
    return shown;
}

void Hide(const char* why) { g_page.Hide(g_switcher, why); }

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_native);
    return s;
}

// The lab reaches this screen without a click, behind a dev flag, the way it reaches the browser.
bool AutoOpenArmed() {
    static const bool s =
        coop::config::ResolveFlag(::coop::config_registry::rows::host_window_autoopen);
    return s && Armed();
}

}  // namespace

void Open()   { g_wantOpenMs.store(::GetTickCount64(), std::memory_order_relaxed); }
void Close()  { g_wantOpenMs.store(0, std::memory_order_relaxed);
                g_wantClose.store(true, std::memory_order_relaxed); }

bool CloseNow() {
    // Enforced: this reaches ProcessEvent through SwitcherSetIndex, so off the game thread it
    // degrades to the deferred close rather than touching the engine.
    if (!ue_wrap::game_thread::IsGameThread()) {
        UE_LOGW("host_window_native: CloseNow off the game thread -- deferring instead "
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

void* BackButton() { return g_backBtn; }
void* NextButton() { return g_hostBtn; }
bool  VersionWarningUp() { return !g_conflictLine.empty(); }

std::wstring SelectedSlot() { return SlotIndex() < 0 ? std::wstring() : g_selectedSlot; }
std::wstring TargetSlot() {
    const int sel = SlotIndex();
    return sel < 0 ? std::wstring() : HD::Target(g_saves[static_cast<size_t>(sel)])->slot;
}
uint32_t     ClicksHandled() { return g_clicksHandled; }
int          BackupRowCount() { return HD::BackupRowCount(); }
bool         BackupRow(int index, void*& box, std::wstring& slot, bool& isMain) {
    return HD::BackupRow(index, box, slot, isMain);
}
int          SaveRowCount() { return g_visibleSaves; }   // shown, not the row vector's high-water mark
void* SaveRowWidget(int index) {
    if (index < 0 || index >= g_visibleSaves || index >= static_cast<int>(g_saveRows.size()))
        return nullptr;
    return g_saveRows[static_cast<size_t>(index)].box;
}
std::wstring SaveRowSlot(int index) {
    if (index < 0 || index >= g_visibleSaves || index >= static_cast<int>(g_saves.size())) return {};
    return g_saves[static_cast<size_t>(index)].slot;
}
void* SaveListWidget() { return g_list; }
void* PreviewImage()   { return HD::PreviewImage(); }
bool  PreviewSettled() { return HD::PreviewSettled(); }

void OnMenuTick(void* menu, void* switcher) {
    if (!Armed() || !menu || !switcher) return;
    g_switcher = switcher;

    if (menu != g_menu) {
        g_menu = menu;
        g_root = nullptr; g_frame = nullptr; g_list = nullptr; g_status = nullptr; g_scrimW = nullptr;
        g_backBtn = nullptr; g_hostBtn = nullptr;
        g_newGameRow = FramedRow{};
        g_saveRows.clear();
        for (int i = 0; i < kConnCount; ++i) g_connRows[i] = FramedRow{};
        HD::Forget(); HU::Forget();
        g_page.ForgetMenu(); g_buildAttempts = 0; g_savesRev = 0; g_synced = false;
        g_lastStatus.clear();   // the widget it cached is gone with the menu
    }
    if (!g_root) {
        // Backed off once hopeless, like both siblings: a persistent donor failure otherwise re-ran
        // the switcher walk and the donor lookups (an engine call and a wstring per child) every
        // menu tick, at ~117 Hz, on the path a version migration lands on.
        if (g_buildAttempts >= 15) {
            static uint64_t sNextTryMs = 0;
            const uint64_t nowTry = ::GetTickCount64();
            if (nowTry < sNextTryMs) return;
            sNextTryMs = nowTry + 1000;
        }
        if (!BuildScreen(switcher)) {
            // A failed build counts whatever failed: counted only on the missing-donor path, the
            // gate above was inert for a shell that would not spawn or a null list, and the tick
            // rebuilt at ~117 Hz forever, spawning a window's worth of UObjects each time.
            ++g_buildAttempts;
            // Said once: the browser's HOST button closes the browser synchronously and then asks
            // for this window, so a build that keeps failing leaves the player on the main menu
            // with no window and no browser, and Open returns void, so the log is the only place
            // the truth can go. Latched: unlatched it ran every menu tick for the intent's 20 s
            // TTL, each line a synchronous flush.
            static bool sSaidSo = false;
            if (!sSaidSo && g_wantOpenMs.load(std::memory_order_relaxed)) {
                sSaidSo = true;
                UE_LOGE("host_window_native: a HOST request is pending but the screen will "
                        "not build (attempt %d) -- the player clicked HOST, the browser "
                        "closed, and nothing opened", g_buildAttempts);
            }
            return;
        }
        if (AutoOpenArmed()) {
            UE_LOGW("host_window_native: [dev] host_window_autoopen=1 -- showing without a click");
            // The same hand-over the real door performs: with both dev flags armed the browser
            // auto-opens too, and opening on top of it would record the browser's index as the one
            // to restore. A test door that differs from the player's door is how a lab result lies.
            ui::server_browser_native::CloseNow();
            Open();
        }
    }
    g_menu = menu;

    if (g_wantClose.exchange(false, std::memory_order_relaxed)) Hide("requested");
    const uint64_t want = g_wantOpenMs.load(std::memory_order_relaxed);
    if (want) {
        const uint64_t age = ::GetTickCount64() - want;
        if (age > kIntentTtlMs) {
            g_wantOpenMs.store(0, std::memory_order_relaxed);
            // Logged, as the browser's expiry is: a HOST click arriving with no menu tick coming
            // otherwise vanished without trace.
            UE_LOGW("host_window_native: a HOST request expired unconsumed after %llu ms "
                    "(ttl %llu) -- no main-menu tick arrived to show the window",
                    static_cast<unsigned long long>(age),
                    static_cast<unsigned long long>(kIntentTtlMs));
        } else if (ui::server_browser_native::IsOpen() || ui::host_session_settings::IsOpen()) {
            // A screen this one replaces is still up (its hide is waiting on a read of the switcher): the
            // intent waits, with its own age still bounding it, or this window would record that screen's
            // page as the one to return to and Back would walk into it.
        } else {
            g_wantOpenMs.store(0, std::memory_order_relaxed);
            // Wait: no page is known to return to, so the intent is kept and the show asked again next tick.
            if (Show() == NS::PageOwner::ShowResult::Wait)
                NS::KeepIntent(g_wantOpenMs, want, uint64_t{0});
        }
    }
    // Reconcile against the live index in both directions: a sibling navigating away is observed,
    // and so is one navigating back. Losing the screen by observation but regaining it only by
    // being told let a caller hand the switcher back by writing the index and leave this window
    // drawn but answering nothing. A failed read of the index is no evidence of a move (see the page
    // owner), and a hide waiting on one takes the whole tick.
    switch (g_page.Tick(g_switcher, g_root != nullptr)) {
    case NS::PageOwner::Step::Idle:
    case NS::PageOwner::Step::Closed:
    case NS::PageOwner::Step::Held:
        return;
    case NS::PageOwner::Step::Revived:
        BecameLive();
        break;
    case NS::PageOwner::Step::Live:
        break;
    }

    SyncSaves();
    HD::Pump();
    g_fit.Tick(g_frame, g_backBtn, SlotIndex() < 0 ? "new game" : "save details");
    UpdateHover();
    PollChrome();
    // The host status is authored on a worker thread and outlives this window's closing, so it is
    // shown here where the action was taken. Edge-gated: an unconditional write cost two
    // dispatches, a wstring and an FText per frame for a string that changes when a host attempt
    // finishes.
    if (g_status) {
        // Module level and cleared with the widget: as a function-local static with process
        // lifetime while g_status is rebuilt empty on every menu instance, a status rendered on one
        // menu left the line blank on the next until the status happened to change, and the reason
        // a session died was gone after a quit and a reopen.
        // A standing version warning takes the line, in the game's out-of-date red.
        const bool warning = !g_conflictLine.empty();
        std::string cur = warning ? g_conflictLine : sm::HostStatus();
        if (cur != g_lastStatus) { g_lastStatus = cur; SetText(g_status, Widen(cur), warning ? kBad : kText); }
    }
}

}  // namespace ui::host_window_native
