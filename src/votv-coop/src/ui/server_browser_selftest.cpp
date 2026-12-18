// ui/server_browser_selftest.cpp -- the native browser's driven self-check: the phase ladder (the counter, the clock, the
// foreground and pointer guards) and the phases that click the action bar, the tabs, Back, HOST and the hosting
// window's exits. The scroll, scrim, Escape, table, row, input and hosting phases are the _scroll, _scrim, _esc, _table, _rows, _input
// and _session files'; each verdict is a log line the test rig asserts on. Runs only under the dev browser auto-open.

#include "ui/server_browser_selftest.h"

#include "ui/server_browser_native.h"   // IsOpen()/Open() -- the click phases drive the real screen
#include "coop/input/input_owner.h"    // synthesized input only lands in a FOREGROUND window
#include "ui/imgui_overlay.h"          // CaptureOwners() -- who is eating the mouse
#include "ui/server_browser_actions.h"  // LastOutcome -- what the action bar phases read
#include "ui/multiplayer_menu.h"       // the Host a game button the HOST phases click
#include "ui/server_browser_selftest_tabs.h"  // the master-tab phases
#include "ui/server_browser_selftest_rows.h"  // the row and pick phases
#include "ui/server_browser_selftest_table.h"  // the sort and search phases
#include "ui/server_browser_selftest_pane.h"   // the section fold phase
#include "ui/server_browser_selftest_include.h"   // the include and double click phases
#include "ui/server_browser_selftest_scroll.h"  // the scroll phases
#include "ui/server_browser_selftest_scrim.h"   // the scrim phases
#include "ui/server_browser_selftest_esc.h"     // the Escape phases
#include "ui/server_browser_selftest_input.h"   // the input-window phases
#include "ui/server_browser_selftest_session.h" // the hosting phases
#include "ui/browser_input_screens.h"  // the direct-connect window the host phases hand over to
#include "ui/native_keys.h"            // EscapeDown -- what the window's messages say of Escape
#include "ui/native_screen.h"          // CursorInWidgetSpace, WidgetContains -- where an aim landed
#include "ui/host_window_native.h"     // ...and what it must open

#include "coop/config/config_selftest.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"   // WidgetIsHovered -- Slate's own read that the pointer is on the button

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace ui::server_browser_selftest {
namespace {

namespace U = ue_wrap::umg;
namespace P = ue_wrap::profile;

// ---- the phase schedule ----
// Named, never literal: a positional case ladder renumbered by hand hides a missed index from
// both a diff and the compiler. The unit is one menu tick (~8.5 ms at the menu's 117 fps); a
// cursor move and its sample must be separate ticks, because the game has not read the move
// in the tick that made it, so the gaps are eight ticks.
// Then re-open and drive Back: ESC closing the screen is no evidence that the chrome does.
constexpr int kReopen         = 88;
// The action bar, after the re-open and before any row is selected: REFRESH is clicked for real, and CONNECT, which
// waits for a picked row, is read disabled (a disabled button raises no click, so there is none to press). The
// outcome of REFRESH is a sentence in the status lines, observable
// to nobody but a human, so server_browser_actions::LastOutcome() exists and this phase reads it.
constexpr int kActRefMove     = 90;
constexpr int kActRefDown     = 98;
constexpr int kActRefUp       = 102;
constexpr int kActRefVerify   = 106;
// The master tabs (Public, Custom), while nothing is selected: a real click on the tab not shown
// must choose that slot and re-feed the list from it -- rows from a Custom master with an address,
// the notice and the disabled Connect and Host for a Custom one with none -- and write the choice
// to the ini; then the tab first shown is clicked back, so every phase below runs on the list it
// was written for. Two verdicts, TABS and TABS BACK.
constexpr int kTabAimOther        = 130;
constexpr int kTabDownOther       = 138;
constexpr int kTabUpOther         = 142;
constexpr int kTabVerifyOther     = 146;  // HOLDING -- until that slot's list is on screen
constexpr int kTabAimBack        = 150;
constexpr int kTabDownBack       = 158;
constexpr int kTabUpBack         = 162;
constexpr int kTabVerifyBack     = 166;  // HOLDING -- until the first slot's list is back
constexpr int kClickMove      = 196;
constexpr int kClickSample    = 204;  // eight ticks after the move -- the scrim's budget
constexpr int kClickDown      = 206;
constexpr int kClickUp        = 210;
constexpr int kClickVerify    = 220;
// Then the HOST link: a click on the main menu Host a game button, once Back has closed the browser.
constexpr int kHostMove       = 234;
constexpr int kHostDown       = 244;
constexpr int kHostUp         = 248;
constexpr int kHostVerify     = 260;
// Then the hosting window's exits. No native VOTV window has an X, so neither does ours: Back and
// ESC are the only ways out, and they fail independently (Back is a pointer click and inherits a
// capture-starved pointer; ESC is a window message the native_keys reader records, and survives
// that), so each gets a phase. What the
// window does with a click on a save is the host-window drill's (coop/dev/host_window_drill).
constexpr int kHostBackMove   = 298;
constexpr int kHostBackDown   = 306;
constexpr int kHostBackUp     = 310;
constexpr int kHostBackVerify = 318;
constexpr int kHostEscReopen  = 326;
constexpr int kHostEscPress   = 332;
constexpr int kHostEscHold    = 338;
constexpr int kHostEscRelease = 342;
constexpr int kHostEscVerify  = 348;

constexpr uint64_t kWindowWaitMs = 15000;  // how long a null active window is a WAIT, not a fault
int      g_refreshReads    = 0;   // consecutive reads of the cursor inside the Refresh button
constexpr uint64_t kRefreshSettleMs = 3000;   // how long a click may take to reach its handler before the verdict is FAIL


int g_selfCheckStep     = -1;  // -1 = idle; the dev scrim self-check's phase counter

// The ladder's one way out. It says where the run ended, so the rig's done marker is this line and never the name of a
// phase that a later phase would overtake.
void Finish() {
    UE_LOGW("server_browser_native: SELFTEST END -- ended at phase %d", g_selfCheckStep);
    g_selfCheckStep = -1;
}

uint64_t g_windowWaitStartMs = 0;
uint64_t g_holdUntilMs       = 0;
int      g_closeHovered      = -1;   // -1 = not sampled; an unrun phase is not a NO

// UWidget::GetDesiredSize, the non-visual proof that a hand-built widget lays out at all;
// resolved lazily, since this runs only inside a dev self-check.
ue_wrap::FVector2D DesiredSizeOf(void* widget) {
    ue_wrap::FVector2D v{0.f, 0.f};
    if (!widget) return v;
    static void* fn = [] {
        void* w = ue_wrap::reflection::FindClass(P::name::WidgetClass);
        return w ? ue_wrap::reflection::FindFunction(w, L"GetDesiredSize") : nullptr;
    }();
    if (!fn) return v;
    ue_wrap::ParamFrame f(fn);
    if (!Call(widget, f)) return v;
    f.GetRaw(L"ReturnValue", &v, sizeof(v));
    return v;
}

// What a phase file answered, applied to the counter: Advance and a fall out of the switch below both move it on by
// one, a Jump sets it and the next tick runs that number.
void Apply(const Move& m) {
    switch (m.kind) {
        case Move::Kind::Advance: ++g_selfCheckStep; break;
        case Move::Kind::Hold: break;
        case Move::Kind::End: Finish(); break;
        case Move::Kind::Jump: g_selfCheckStep = m.to; break;
    }
}

}  // namespace

int CursorInside(void* w) {
    long hx = 0, hy = 0;
    return ui::native_screen::CursorInWidgetSpace(hx, hy) && ui::native_screen::WidgetContains(w, hx, hy) ? 1 : 0;
}

void MoveToClient(const Frame& f, int cx, int cy) {
    POINT pt{cx, cy};
    if (::ClientToScreen(static_cast<HWND>(f.hwnd), &pt)) ::SetCursorPos(pt.x, pt.y);
}

// Place the pointer at a point in Slate's absolute space, which is desktop pixels (measured: the
// child table in native_screen's probe puts rows at desktop y 496..752 with the panel at
// (796,496), the space GetCursorPos reports), so this is a straight SetCursorPos and every caller
// hands it a WidgetScreenRect unchanged. A ClientToScreen here moves every aim by the client
// origin and lands the cursor below the last live row.
void PlaceCursorOnAbsolute(float absX, float absY) {
    ::SetCursorPos(static_cast<long>(absX), static_cast<long>(absY));
}

// The scrim is functional, not decorative (it eats a click that misses the window), so "it looks
// dim" is not evidence: put the cursor outside the window and ask Slate whether the scrim is under
// it, with a window hit checked too so a scrim that answers true everywhere is not a pass. Runs
// only under the dev browser auto-open, once; the move and the sample are separate ticks.
void Tick(void* scrim, void* list, void* exitBtn) {
    if (g_selfCheckStep < 0 || !scrim) return;
    // We drive input, so we must own the foreground: keybd_event and mouse_event inject into the
    // system queue and land in whatever window is foreground, so a run without focus sends ESC and
    // the click elsewhere and then blames the feature. GetForegroundWindow plus the ownership
    // predicate is the question; GetActiveWindow answers for the calling thread only. Not ours is a
    // bounded wait, then a loud disarm, never a silent one.
    HWND hwnd = ::GetForegroundWindow();
    RECT cr{};
    if (!hwnd || !coop::input::input_owner::IsForeground() || !::GetClientRect(hwnd, &cr)) {
        if (!g_windowWaitStartMs) g_windowWaitStartMs = ::GetTickCount64();
        if (::GetTickCount64() - g_windowWaitStartMs >= kWindowWaitMs) {
            UE_LOGE("server_browser_native: SELFTEST DISARMED -- our window was not the "
                    "FOREGROUND window for %llu ms (fg=%p), so any key or click this test "
                    "synthesizes would land in someone else's window. Every verdict below "
                    "is ABSENT because the harness stood down, not because the feature is "
                    "missing. Give the game focus and re-run.",
                    static_cast<unsigned long long>(kWindowWaitMs), hwnd);
            Finish();
        }
        return;
    }
    g_windowWaitStartMs = 0;   // it came back; a later blip starts its own patience

    // The second precondition: an ImGui surface that is up owns the mouse, HandleWindowMessage swallows
    // every mouse message and SetCursorPosDetour returns TRUE without moving the pointer, so a
    // perfect aim at a perfect widget is never delivered to the game (measured: the
    // config-review panel, armed at boot by an ini finding, held the pointer at client (0,0) for a
    // whole run). This refuses to produce a verdict rather than a false one.
    {
        const std::string owners = ui::imgui_overlay::CaptureOwners();
        if (owners != "none") {
            UE_LOGE("server_browser_native: SELFTEST DISARMED -- [%s] owns the mouse, so the "
                    "game receives no pointer messages and cursor writes are swallowed by our "
                    "own detour. Every hover and click verdict below is ABSENT because the "
                    "harness stood down; NONE of it is evidence about this screen. Close that "
                    "surface (or stop it arming) and re-run.", owners.c_str());
            Finish();
            return;
        }
    }

    const int w = cr.right - cr.left, h = cr.bottom - cr.top;
    const uint64_t nowMs = ::GetTickCount64();

    // The scroll, scrim, Escape, input and hosting phases are their own files'; each answers what the counter does.
    const Frame frame{scrim, list, exitBtn, hwnd, w, h, nowMs, g_holdUntilMs};
    if (scroll::Owns(g_selfCheckStep)) { Apply(scroll::Run(g_selfCheckStep, frame)); return; }
    if (table::Owns(g_selfCheckStep)) { Apply(table::Run(g_selfCheckStep, frame)); return; }
    if (pane::Owns(g_selfCheckStep)) { Apply(pane::Run(g_selfCheckStep, frame)); return; }
    if (include::Owns(g_selfCheckStep)) { Apply(include::Run(g_selfCheckStep, frame)); return; }
    if (scrim::Owns(g_selfCheckStep)) { Apply(scrim::Run(g_selfCheckStep, frame)); return; }
    if (esc::Owns(g_selfCheckStep)) { Apply(esc::Run(g_selfCheckStep)); return; }
    if (input::Owns(g_selfCheckStep)) { Apply(input::Run(g_selfCheckStep, frame)); return; }
    if (session::Owns(g_selfCheckStep)) { Apply(session::Run(g_selfCheckStep, frame)); return; }

    switch (g_selfCheckStep) {
        case kReopen:
            // ESC has closed the screen; re-open it through the public Open(), the Join a game
            // button's call, so Back is driven against a screen that came up the ordinary way.
            if (!exitBtn) {
                UE_LOGE("server_browser_native: BROWSER BACK SKIP -- no X was built, so "
                        "whether the chrome closes this screen is UNMEASURED");
                Finish();
                return;
            }
            ui::server_browser_native::Open();
            g_holdUntilMs = nowMs + kRefreshSettleMs;   // the action bar phase below waits for the screen to be on show
            break;
        // ---- the action bar: REFRESH is clicked, CONNECT is read ----
        // Read the rect Slate cached, put the real cursor on its centre, let Slate complete it
        // into the button's bound click. Nothing calls DoRefresh directly: the defect this screen
        // has suffered is a control that draws and cannot be reached.
        case kActRefMove: {
            // The screen was re-opened a phase ago: the aim waits until it is on show, so the rect read is the placed one.
            if (!ui::server_browser_native::IsOpen() && nowMs < g_holdUntilMs) return;
            void* btn = ui::server_browser_actions::RefreshButton();
            ue_wrap::FVector2D tl{}, sz{};
            if (!btn || !U::WidgetScreenRect(btn, tl, sz) || sz.X < 1.f || sz.Y < 1.f) {
                UE_LOGE("server_browser_native: ACTION BAR SKIP -- REFRESH reports no usable "
                        "geometry (btn=%p %.0fx%.0f). Whether the action bar can be reached "
                        "at all is UNMEASURED; the row phases below still run.",
                        btn, sz.X, sz.Y);
                // Fall through to the check below rather than abort: the action bar is not a
                // precondition for anything after it.
                g_selfCheckStep = kActConnCheck - 1;
                return;
            }
            UE_LOGW("server_browser_native: REFRESH at desktop (%.0f,%.0f) %.0fx%.0f -- clicking it",
                    tl.X, tl.Y, sz.X, sz.Y);
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f,
                                tl.Y + sz.Y * 0.5f);
            g_refreshReads = 0;
            g_holdUntilMs = nowMs + kRefreshSettleMs;   // the bound on the aim below, which can only say INVALID
            break;
        }
        case kActRefDown: {
            // Press only on the evidence the pointer is on the button: inside its rect on two reads in a row, and Slate reads
            // the button hovered. A cursor move is read by the game on its own tick, so this is the wait for it.
            void* btn = ui::server_browser_actions::RefreshButton();
            bool hovered = false;
            const bool haveHover = btn && U::WidgetIsHovered(btn, hovered);
            g_refreshReads = CursorInside(btn) ? g_refreshReads + 1 : 0;
            if (!(g_refreshReads >= 2 && haveHover && hovered)) {
                if (nowMs < g_holdUntilMs) return;
                UE_LOGE("server_browser_native: REFRESH INVALID -- the pointer never settled on the button (inside reads=%d, "
                        "hover readable=%d, hovered=%d), so whether a click reaches it is UNMEASURED -- not passing.",
                        g_refreshReads, haveHover ? 1 : 0, hovered ? 1 : 0);
                g_selfCheckStep = kActConnCheck - 1;
                return;
            }
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        }
        case kActRefUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            g_holdUntilMs = nowMs + kRefreshSettleMs;
            break;
        case kActRefVerify: {
            const char* out = ui::server_browser_actions::LastOutcome();
            const bool reached = out && std::strcmp(out, "refresh") == 0;
            if (!reached && nowMs < g_holdUntilMs) return;
            if (reached)
                UE_LOGW("server_browser_native: REFRESH PASS -- a real click on REFRESH "
                        "reached the handler (outcome '%s'). The list can be re-fetched on "
                        "demand and not only on the 5 s timer.", out);
            else
                UE_LOGE("server_browser_native: REFRESH FAIL -- the click did not reach the "
                        "handler (outcome '%s', cursor inside the button=%d, screen on show=%d). Either the button is "
                        "not hit-testable or the button's click is not bound.",
                        out ? out : "(null)", CursorInside(ui::server_browser_actions::RefreshButton()),
                        ui::server_browser_native::IsOpen() ? 1 : 0);
            break;
        }
        case kTabAimOther:
        case kTabAimBack: {
            float x = 0.f, y = 0.f;
            if (!tabs::Aim(g_selfCheckStep == kTabAimOther, x, y)) {
                Finish();   // a decided FAIL ends the drill: no later phase runs
                return;
            }
            PlaceCursorOnAbsolute(x, y);
            break;
        }
        case kTabDownOther:
        case kTabDownBack:
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kTabUpOther:
        case kTabUpBack:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            g_holdUntilMs = nowMs + kRowWaitMs;
            break;
        case kTabVerifyOther:
        case kTabVerifyBack:
            switch (tabs::Verify(g_selfCheckStep == kTabVerifyOther, nowMs >= g_holdUntilMs)) {
            case tabs::Verdict::Waiting: return;
            case tabs::Verdict::Stopped: Finish(); return;   // FAIL or INVALID ends the drill
            case tabs::Verdict::Passed: break;
            }
            break;
        case kActConnCheck:
        case kRowMove:
        case kRowRead:
        case kRowDown:
        case kRowUp:
        case kRowVerify:
        case kSkinAimOther:
        case kSkinHoldOther:
        case kSkinAimSelf:
        case kSkinHoldSelf:
            // The row and pick phases are server_browser_selftest_rows.cpp's; the counter, the clock
            // and the jump to the Back click phases stay here.
            switch (rows::Run(g_selfCheckStep, list, nowMs, g_holdUntilMs)) {
            case rows::Flow::Advance: break;
            case rows::Flow::Hold: return;
            case rows::Flow::SkipToClick: g_selfCheckStep = kClickMove - 1; return;
            }
            break;
        case kClickMove: {
            // Ask the engine where the button is; do not compute it or hunt for it. A hard-coded
            // estimate is a second implementation of a layout the engine already performed, and a
            // sweep of that region inherits the guess. WidgetScreenRect reads Slate's own cached
            // geometry, correct under any window size, UI scale or layout edit, and keeps the two
            // failure modes apart: an empty rect means the button was never placed, a good rect
            // the cursor is not inside after the move means the aim did not land.
            ue_wrap::FVector2D tl{}, size{};
            const bool haveRect = U::WidgetScreenRect(exitBtn, tl, size);
            const ue_wrap::FVector2D want = DesiredSizeOf(exitBtn);
            if (!haveRect) {
                UE_LOGE("server_browser_native: BROWSER BACK SKIP -- Slate would not report "
                        "the X's geometry, so this run cannot say where it is. The link that "
                        "failed is named in the umg: line above; nothing below is a verdict "
                        "about the button.");
                Finish();
                return;
            }
            // Allotted and desired printed together: equal and non-zero, the row gave the button
            // what it asked for; allotted (0,0) against a desired (53,48), a slot problem invisible
            // to any amount of clicking.
            UE_LOGW("server_browser_native: X geometry -- allotted %.0fx%.0f at desktop "
                    "(%.0f,%.0f), desired %.0fx%.0f, client %dx%d",
                    size.X, size.Y, tl.X, tl.Y, want.X, want.Y, w, h);
            // Calibration: a coordinate is meaningless without its space. The scrim is the ruler
            // (it spans the whole screen, proven by the scrim phase above), so its rect states the space's
            // extent; the list is the second reading.
            {
                ue_wrap::FVector2D stl{}, ssz{}, ltl{}, lsz{};
                float uiScale = 0.f;
                const bool haveScrim = U::WidgetScreenRect(scrim, stl, ssz, &uiScale);
                const bool haveList  = U::WidgetScreenRect(list, ltl, lsz);
                UE_LOGW("server_browser_native: space calibration -- scrim %s%.0fx%.0f at "
                        "(%.0f,%.0f), list %s%.0fx%.0f at (%.0f,%.0f), UI scale %.3f. A scrim "
                        "of exactly the client size means absolute space IS client pixels, "
                        "whatever the UI scale.",
                        haveScrim ? "" : "UNREAD ", ssz.X, ssz.Y, stl.X, stl.Y,
                        haveList ? "" : "UNREAD ", lsz.X, lsz.Y, ltl.X, ltl.Y, uiScale);
                // And something reads it: every aim here is a SetCursorPos, which takes pixels, at
                // a point in absolute space, so the harness holds only while the two coincide. The
                // UI scale no longer breaks that -- the rects carry it -- but a desktop scaled by
                // the OS, or a viewport short of its window, still would. So say VOID, loudly.
                if (haveScrim && w > 0 && h > 0) {
                    const float sx = ssz.X / static_cast<float>(w);
                    const float sy = ssz.Y / static_cast<float>(h);
                    if (sx < 0.99f || sx > 1.01f || sy < 0.99f || sy > 1.01f)
                        UE_LOGE("server_browser_native: SPACE VOID -- the scrim spans "
                                "%.0fx%.0f in absolute space over a %dx%d client (%.3fx%.3f), "
                                "so absolute space is NOT client pixels here. Every driven "
                                "click in this run aims at the wrong place and every geometry "
                                "verdict below is meaningless: look for display scaling on the "
                                "desktop or a viewport that does not fill the window; do not "
                                "read the failures as widget defects.",
                                ssz.X, ssz.Y, w, h, sx, sy);
                }
            }
            if (size.X < 1.f || size.Y < 1.f) {
                UE_LOGE("server_browser_native: BROWSER BACK FAIL -- the X occupies %.0fx%.0f "
                        "px, so it has no hit area at all. This is a LAYOUT defect, not a "
                        "click one: no cursor position can reach it. Check BuildButton's "
                        "HorizontalBox slot against the title text's fill weight.",
                        size.X, size.Y);
                Finish();
                return;
            }
            // Slate's absolute space is desktop pixels at scale 1 (the calibration above), so the
            // rect is handed over unchanged.
            PlaceCursorOnAbsolute(tl.X + size.X * 0.5f, tl.Y + size.Y * 0.5f);
            break;
        }
        case kClickSample:
            // Sampled eight ticks after the move, and before the click, so the verdict can
            // separate "never got there" from "got there and nothing happened".
            g_closeHovered = CursorInside(exitBtn);
            UE_LOGW("server_browser_native: the cursor is inside the X's rect=%d (list=%d scrim=%d "
                    "at the same moment) -- clicking there now",
                    g_closeHovered, CursorInside(list), CursorInside(scrim));
            break;
        case kClickDown:
            // Press and hold across ticks, as a hand does: a down and up inside one tick is a click
            // no hand makes.
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kClickUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            break;
        case kClickVerify:
            if (!ui::server_browser_native::IsOpen())
                UE_LOGW("server_browser_native: BROWSER BACK PASS -- a synthesized click "
                        "on Back closed the screen (hovered=%d). The chrome is a real "
                        "way out, not just a drawing.", g_closeHovered);
            else if (g_closeHovered == 0)
                UE_LOGE("server_browser_native: BROWSER BACK FAIL -- the screen is still "
                        "open, and the cursor was NOT inside the rect Slate itself reported "
                        "for the X, so the aim never landed. Look at the pointer (an overlay "
                        "that owns the mouse, display scaling), not at the button.");
            else
                UE_LOGE("server_browser_native: BROWSER BACK FAIL -- the cursor WAS over "
                        "the X (inside=1) and a full press-release was delivered, yet the "
                        "screen is still open. The button draws but does not close.");
            break;   // the browser is closed now: the HOST phases click the main menu button
        case kHostMove: {
            void* host = coop::multiplayer_menu::HostButton();
            ue_wrap::FVector2D tl{}, sz{};
            if (!host || !U::WidgetScreenRect(host, tl, sz) || sz.X < 1.f || sz.Y < 1.f) {
                UE_LOGE("server_browser_native: HOST LINK SKIP -- the main menu Host a game button has no "
                        "usable rect (built=%d), so whether the hosting window can be "
                        "reached from the main menu is UNMEASURED", host ? 1 : 0);
                Finish();
                return;
            }
            UE_LOGW("server_browser_native: Host a game button at desktop (%.0f,%.0f) %.0fx%.0f "
                    "-- clicking it", tl.X, tl.Y, sz.X, sz.Y);
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f,
                                tl.Y + sz.Y * 0.5f);
            break;
        }
        case kHostDown:
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kHostUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            break;
        case kHostVerify: {
            // The door is the main menu's Host a game button; the browser was closed by Back before it.
            const bool hostUp = ui::host_window_native::IsOpen();
            if (hostUp)
                UE_LOGW("server_browser_native: HOST LINK PASS -- a real click on Host a game "
                        "in the main menu opened the hosting window.");
            else
                UE_LOGE("server_browser_native: HOST LINK FAIL -- after a real click on the "
                        "main menu Host a game button the hosting window is not open.");
            if (!hostUp) { Finish(); return; }   // no window: nothing to click in
            break;
        }
        case kHostBackMove: {
            void* b = ui::host_window_native::BackButton();
            ue_wrap::FVector2D tl{}, sz{};
            if (!b || !U::WidgetScreenRect(b, tl, sz) || sz.X < 1.f) {
                UE_LOGE("host_window_native: HOST BACK SKIP -- the Back button %s, so whether "
                        "a player can leave this window is UNMEASURED. That is not a pass, and "
                        "with the X gone it is the only POINTER exit there is.",
                        b ? "has no readable rect" : "does not exist");
                Finish();
                return;
            }
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
            UE_LOGW("host_window_native: HOST BACK at desktop (%.0f,%.0f) %.0fx%.0f -- clicking it",
                    tl.X, tl.Y, sz.X, sz.Y);
            break;
        }
        case kHostBackDown:
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kHostBackUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            break;
        case kHostBackVerify: {
            if (!ui::host_window_native::IsOpen())
                UE_LOGW("host_window_native: HOST BACK PASS -- a real click on Back closed the "
                        "hosting window. With the X gone this is the pointer exit, and it answers.");
            else
                UE_LOGE("host_window_native: HOST BACK FAIL -- the window is STILL OPEN after a "
                        "real press-release on the centre of the rect Slate reported for Back. "
                        "The X was deleted on the premise that this button answers; it does not, "
                        "so the window is pointer-inescapable and the deletion must revert.");
            break;
        }
        case kHostEscReopen:
            // ESC is a separate exit and owes a separate measurement: it is the one that survives a
            // capture-starved pointer, so a green Back says nothing about it.
            ui::host_window_native::Open();
            UE_LOGW("host_window_native: HOST ESC -- reopened the window to drive its keyboard exit");
            break;
        case kHostEscPress:
            ::keybd_event(VK_ESCAPE, 0, 0, 0);
            break;
        case kHostEscHold: {
            uint32_t press = 0;
            UE_LOGW("host_window_native: HOST ESC held -- the window's Escape reads %s at this tick, which "
                    "is what the screen's release edge comes from",
                    ui::native_keys::EscapeDown(press) ? "DOWN" : "UP");
            break;
        }
        case kHostEscRelease:
            ::keybd_event(VK_ESCAPE, 0, KEYEVENTF_KEYUP, 0);
            break;
        case kHostEscVerify: {
            if (!ui::host_window_native::IsOpen())
                UE_LOGW("host_window_native: HOST ESC PASS -- a real VK_ESCAPE press-release "
                        "closed the hosting window. Both of its exits are now measured.");
            else
                UE_LOGE("host_window_native: HOST ESC FAIL -- the window is STILL OPEN after a "
                        "real VK_ESCAPE press-release. With the X gone and this dead, a player "
                        "whose pointer is starved of mouse messages cannot leave at all.");
            // Ask for the direct-connect window so the next phase has something to measure;
            // deferred through Open(), like every consumer.
            ui::browser_input_screens::Open(ui::browser_input_screens::Kind::DirectConnect);
            // Break, not return: the step counter increments after the switch, so a return from a
            // case repeats the phase forever. A phase that ends the run sets step -1 and returns; a
            // phase that hands over breaks.
            break;
        }
        default:
            break;
    }
    ++g_selfCheckStep;
}

void Arm() {
    g_selfCheckStep = 0;
    session::Reset();
}

}  // namespace ui::server_browser_selftest
