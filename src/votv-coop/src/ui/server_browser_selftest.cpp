// ui/server_browser_selftest.cpp -- the native browser's driven self-check: the phase ladder (the counter, the clock, the
// harness guards), the posted input every phase presses with, and the phases that click the action bar, the tabs and Back.
// The scroll, scrim, Escape, table, row, pane, include and input phases are the _scroll, _scrim, _esc, _table, _rows,
// _pane, _include and _input files'; each verdict is a log line the test rig asserts on. Runs only under
// browser_selftest.

#include "ui/server_browser_selftest.h"

#include "ui/server_browser_native.h"   // IsOpen()/Open() -- the click phases drive the real screen
#include "ui/imgui_overlay.h"          // CaptureOwners() -- who is eating the mouse
#include "ui/server_browser_actions.h"  // LastOutcome -- what the action bar phases read
#include "ui/server_browser_selftest_tabs.h"  // the master-tab phases
#include "ui/server_browser_selftest_rows.h"  // the row and pick phases
#include "ui/server_browser_selftest_table.h"  // the sort and search phases
#include "ui/server_browser_selftest_pane.h"   // the section fold phase
#include "ui/server_browser_selftest_include.h"   // the include and double click phases
#include "ui/server_browser_selftest_scroll.h"  // the scroll phases
#include "ui/server_browser_selftest_scrim.h"   // the scrim phases
#include "ui/server_browser_selftest_esc.h"     // the Escape phases
#include "ui/server_browser_selftest_input.h"   // the input-window phases
#include "ui/browser_input_screens.h"  // the direct-connect window the input phases measure
#include "ui/native_pointer.h"         // the held pointer the posted messages move
#include "ui/native_screen.h"          // CursorInWidgetSpace, WidgetContains -- where the pointer is

#include "coop/dev/drill_cursor.h"     // Slate's cursor is the held pointer, so a posted press completes a click
#include "coop/dev/game_window.h"      // the window the input is posted to
#include "coop/dev/posted_click.h"     // the aim, press, release loop

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"  // DrainSerial -- posted input has been run
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace ui::server_browser_selftest {
namespace {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace PC = coop::dev::posted_click;

// ---- the phase schedule ----
// Named, never literal: a positional case ladder renumbered by hand hides a missed index from
// both a diff and the compiler. One phase runs per menu tick and ends on a state it reads back;
// a phase file's numbers stand in its header, and one counter runs through them all.
// Then re-open and drive Back: ESC closing the screen is no evidence that the chrome does.
constexpr int kReopen         = 20;
// The action bar, after the re-open and before any row is selected: REFRESH is clicked, and CONNECT, which
// waits for a picked row, is read disabled (a disabled button raises no click, so there is none to press). The
// outcome of REFRESH is a sentence in the status lines, observable
// to nobody but a human, so server_browser_actions::LastOutcome() exists and this phase reads it.
constexpr int kActRefLaid     = 21;  // WAITING -- until the re-opened screen has laid the button out
constexpr int kActRefClick    = 22;
constexpr int kActRefVerify   = 23;
// The master tabs (Public, Custom), while nothing is selected: a click on the tab not shown
// must choose that slot and re-feed the list from it -- rows from a Custom master with an address,
// the notice and the disabled Connect and Host for a Custom one with none -- and write the choice
// to the ini; then the tab first shown is clicked back, so every phase below runs on the list it
// was written for. Two verdicts, TABS and TABS BACK.
constexpr int kTabAimOther        = 36;
constexpr int kTabClickOther      = 37;
constexpr int kTabVerifyOther     = 38;  // HOLDING -- until that slot's list is on screen
constexpr int kTabAimBack         = 39;
constexpr int kTabClickBack       = 40;
constexpr int kTabVerifyBack      = 41;  // HOLDING -- until the first slot's list is back
constexpr int kClickMove      = pane::kShotAfter;   // the pane shots end where Back is clicked
constexpr int kClickBack      = kClickMove + 1;
constexpr int kClickVerify    = kClickBack + 1;

int g_selfCheckStep     = -1;  // -1 = idle; the dev scrim self-check's phase counter

// ---- the posted input ----
enum class Press { Idle, Aim, Down, Up, Released };
Press    g_press          = Press::Idle;
PC::Aim  g_aim;
void*    g_target         = nullptr;   // the widget the click in hand began on
uint64_t g_pressUntilMs   = 0;
uint64_t g_releaseMs      = 0;
bool     g_pointerUsed    = false;   // this run took the pointer, so this run gives it back
bool     g_inputSeen      = false;   // the posted keys or notch have left the window's queue
uint64_t g_inputSerial    = 0;       // ...and the drain count at that moment

// The ladder's one way out. It says where the run ended, so the rig's done marker is this line and never the name of a
// phase that a later phase would overtake.
void Finish() {
    UE_LOGW("server_browser_native: SELFTEST END -- ended at phase %d", g_selfCheckStep);
    g_selfCheckStep = -1;
    if (g_press == Press::Up) PC::PostUp(g_aim);   // stood down in mid-press: the game is not left holding the button
    g_press = Press::Idle;
    if (g_pointerUsed) ui::native_pointer::Release();
    g_pointerUsed = false;
}

uint64_t g_holdUntilMs       = 0;

// A click that did not land measures nothing about the control, so it is never a FAIL.
Click Missed(const char* verdict, const char* what, const char* why) {
    g_press = Press::Idle;
    UE_LOGE("server_browser_native: %s INVALID -- the click on %s did not land: %s. Whether it works is UNMEASURED "
            "-- not passing.", verdict, what, why);
    return Click::Invalid;
}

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

// The browser is closed. Ask for the direct-connect window the input phases measure, deferred through Open() like
// every consumer; the first input phase waits for it to show.
void OpenDirectConnect(uint64_t nowMs) {
    ui::browser_input_screens::Open(ui::browser_input_screens::Kind::DirectConnect);
    g_holdUntilMs = nowMs + kWaitMs;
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

bool Usable(void* w) {
    ue_wrap::FVector2D tl{}, sz{};
    return w && U::WidgetScreenRect(w, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
}

Click ClickStep(void* widget, const char* verdict, const char* what, const ue_wrap::FVector2D* point) {
    const uint64_t now = ::GetTickCount64();
    if (g_press == Press::Idle) {
        if (!point && !Usable(widget)) return Click::NoRect;
        g_aim = PC::Aim{};
        g_target = widget;
        g_press = Press::Aim;
        g_pressUntilMs = now + kWaitMs;
        g_pointerUsed = true;
    }
    // Until the release the target must stand; after it the click may be what took it away.
    if (g_press != Press::Released && widget != g_target)
        return Missed(verdict, what, "the target went away or was replaced before the release");
    switch (g_press) {
        case Press::Aim:
            switch (point ? PC::AimAtPoint(g_aim, point->X, point->Y) : PC::AimAtWidget(g_aim, widget)) {
                case PC::Aimed::Wait: break;
                case PC::Aimed::NoWindow: return Missed(verdict, what, "the game window was not found to post to");
                case PC::Aimed::Covered: return Missed(verdict, what, PC::kCoveredText);
                case PC::Aimed::On: g_press = Press::Down; break;
            }
            break;
        case Press::Down:
            switch (PC::PostDown(g_aim, widget)) {
                case PC::Pressed::Sent: g_press = Press::Up; break;
                case PC::Pressed::Moved: g_press = Press::Aim; break;
                case PC::Pressed::NoWindow: return Missed(verdict, what, "the game window was not found to post to");
            }
            break;
        case Press::Up:
            switch (PC::AwaitPress(g_aim, widget, what)) {
                case PC::Landing::Wait: break;
                case PC::Landing::Lost: g_press = Press::Aim; break;
                case PC::Landing::GaveUp: return Missed(verdict, what, PC::kNeverPressedText);
                case PC::Landing::Landed:
                    if (!PC::PostUp(g_aim)) return Missed(verdict, what, "the game window was not found to post to");
                    g_releaseMs = now;
                    g_press = Press::Released;
                    break;
            }
            break;
        case Press::Released:
            if (PC::ClickHandled(g_aim)) {
                if (const char* const lost = PC::LostClick(false)) return Missed(verdict, what, lost);
                g_press = Press::Idle;
                return Click::Done;
            }
            break;
        case Press::Idle:
            break;
    }
    if (now >= g_pressUntilMs)
        return Missed(verdict, what, g_press == Press::Released ? "the posted release was never handled"
                                                               : "the pointer never got to press it");
    return Click::Waiting;
}

uint64_t LastReleaseMs() { return g_releaseMs; }

void MovePointer(long x, long y) {
    coop::dev::drill_cursor::EnsureInstalled();
    if (!ui::native_pointer::Held()) ui::native_pointer::Hold();
    g_pointerUsed = true;
    PC::Move(g_aim, x, y);
}

bool PointerAt(long x, long y) {
    long px = 0, py = 0;
    return ui::native_pointer::Client(px, py) && px == x && py == y;
}

void InputPosted() { g_inputSeen = false; }

bool InputRead(unsigned first, unsigned last) {
    if (!g_inputSeen) {
        MSG m;
        const HWND w = coop::dev::game_window::GameWindow();
        if (!w || ::PeekMessageW(&m, w, first, last, PM_NOREMOVE) != 0) return false;
        g_inputSeen = true;
        g_inputSerial = ue_wrap::game_thread::DrainSerial();
        return false;
    }
    return ue_wrap::game_thread::DrainSerial() > g_inputSerial;
}

int CursorInside(void* w) {
    long hx = 0, hy = 0;
    return ui::native_screen::CursorInWidgetSpace(hx, hy) && ui::native_screen::WidgetContains(w, hx, hy) ? 1 : 0;
}

// Runs only under browser_selftest, once. Every press is a posted window message and the
// pointer is a held one, so the run needs no focus and leaves the person's mouse alone.
void Tick(void* scrim, void* list, void* exitBtn) {
    if (g_selfCheckStep < 0 || !scrim) return;
    // Slate completes a click only on a hovered button, and takes its hover from the OS cursor: without the drill cursor
    // every posted press would reach a button that reads unhovered.
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        UE_LOGE("server_browser_native: SELFTEST DISARMED -- the drill cursor is not installed, so no posted click "
                "can complete. Every verdict below is ABSENT because the harness stood down, not because the "
                "feature is missing. Run with drill_cursor=1.");
        Finish();
        return;
    }

    // The second precondition: an ImGui surface that is up owns the mouse, HandleWindowMessage swallows
    // every mouse message before the game reads it, so a press at a perfect widget is never
    // delivered: a surface armed at boot holds for a whole run. This refuses to produce a verdict
    // rather than a false one.
    {
        const std::string owners = ui::imgui_overlay::CaptureOwners();
        if (owners != "none") {
            UE_LOGE("server_browser_native: SELFTEST DISARMED -- [%s] owns the mouse, so the "
                    "game receives no pointer messages. Every hover and click verdict below is "
                    "ABSENT because the harness stood down; NONE of it is evidence about this "
                    "screen. Close that surface (or stop it arming) and re-run.", owners.c_str());
            Finish();
            return;
        }
    }

    const HWND win = coop::dev::game_window::GameWindow();
    RECT cr{};
    if (!win || !::GetClientRect(win, &cr)) {
        UE_LOGE("server_browser_native: SELFTEST DISARMED -- the game window was not found to post to, so every "
                "verdict below is ABSENT.");
        Finish();
        return;
    }
    const int w = cr.right - cr.left, h = cr.bottom - cr.top;
    const uint64_t nowMs = ::GetTickCount64();

    // The scroll, scrim, Escape, input and include phases are their own files'; each answers what the counter does.
    const Frame frame{scrim, list, exitBtn, w, h, nowMs, g_holdUntilMs};
    if (scroll::Owns(g_selfCheckStep)) { Apply(scroll::Run(g_selfCheckStep, frame)); return; }
    if (table::Owns(g_selfCheckStep)) { Apply(table::Run(g_selfCheckStep, frame)); return; }
    if (pane::Owns(g_selfCheckStep)) { Apply(pane::Run(g_selfCheckStep, frame)); return; }
    if (include::Owns(g_selfCheckStep)) { Apply(include::Run(g_selfCheckStep, frame)); return; }
    if (scrim::Owns(g_selfCheckStep)) { Apply(scrim::Run(g_selfCheckStep, frame)); return; }
    if (esc::Owns(g_selfCheckStep)) { Apply(esc::Run(g_selfCheckStep, frame)); return; }
    if (input::Owns(g_selfCheckStep)) { Apply(input::Run(g_selfCheckStep, frame)); return; }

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
            g_holdUntilMs = nowMs + kWaitMs;   // the action bar phase below waits for the screen to be on show
            break;
        // ---- the action bar: REFRESH is clicked, CONNECT is read ----
        // A posted pointer walks to the button and presses it, and Slate completes it into the
        // button's bound click. Nothing calls DoRefresh directly: the defect this screen
        // has suffered is a control that draws and cannot be reached.
        case kActRefLaid:
            // The screen was re-opened a phase ago: the aim waits until it is on show and laid out. A button that never is
            // gets its SKIP from the phase below.
            if (!(ui::server_browser_native::IsOpen() && Usable(ui::server_browser_actions::RefreshButton())) &&
                nowMs < g_holdUntilMs)
                return;
            break;
        case kActRefClick: {
            void* btn = ui::server_browser_actions::RefreshButton();
            switch (ClickStep(btn, "REFRESH", "REFRESH")) {
                case Click::Waiting: return;
                case Click::Done: break;
                case Click::Invalid:
                    g_selfCheckStep = kActConnCheck;
                    return;
                case Click::NoRect: {
                    ue_wrap::FVector2D tl{}, sz{};
                    if (btn) U::WidgetScreenRect(btn, tl, sz);
                    UE_LOGE("server_browser_native: ACTION BAR SKIP -- REFRESH reports no usable "
                            "geometry (btn=%p %.0fx%.0f). Whether the action bar can be reached "
                            "at all is UNMEASURED; the row phases below still run.",
                            btn, sz.X, sz.Y);
                    // On to the check below rather than abort: the action bar is not a
                    // precondition for anything after it.
                    g_selfCheckStep = kActConnCheck;
                    return;
                }
            }
            break;
        }
        case kActRefVerify: {
            const char* out = ui::server_browser_actions::LastOutcome();
            if (out && std::strcmp(out, "refresh") == 0) {
                UE_LOGW("server_browser_native: REFRESH PASS -- a posted click on REFRESH "
                        "reached the handler (outcome '%s'). The list can be re-fetched on "
                        "demand and not only on the 5 s timer.", out);
            } else {
                PC::LostClick();
                UE_LOGE("server_browser_native: REFRESH FAIL -- the click did not reach the "
                        "handler (outcome '%s', cursor inside the button=%d, screen on show=%d). Either the button is "
                        "not hit-testable or the button's click is not bound.",
                        out ? out : "(null)", CursorInside(ui::server_browser_actions::RefreshButton()),
                        ui::server_browser_native::IsOpen() ? 1 : 0);
            }
            break;
        }
        case kTabAimOther:
        case kTabAimBack:
            if (!tabs::Prepare(g_selfCheckStep == kTabAimOther)) {
                Finish();   // a decided FAIL ends the drill: no later phase runs
                return;
            }
            break;
        case kTabClickOther:
        case kTabClickBack: {
            const bool toOther = g_selfCheckStep == kTabClickOther;
            const char* verdict = toOther ? "TABS" : "TABS BACK";
            switch (ClickStep(tabs::Target(toOther), verdict, "the master tab")) {
                case Click::Waiting: return;
                case Click::Done: break;
                case Click::Invalid: Finish(); return;
                case Click::NoRect:
                    UE_LOGE("server_browser_native: %s INVALID -- the tab lost its rect before the click.", verdict);
                    Finish();
                    return;
            }
            g_holdUntilMs = nowMs + kRowWaitMs;
            break;
        }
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
        case kRowClick:
        case kRowVerify:
        case kSkinAimOther:
        case kSkinHoldOther:
        case kSkinAimSelf:
        case kSkinHoldSelf:
            // The row and pick phases are server_browser_selftest_rows.cpp's; the counter, the clock
            // and the jump to the pane shots stay here.
            switch (rows::Run(g_selfCheckStep, list, nowMs, g_holdUntilMs)) {
            case rows::Flow::Advance: break;
            case rows::Flow::Hold: return;
            case rows::Flow::SkipToClick: g_selfCheckStep = pane::kShotPick; return;   // the pane shots need one row, not five
            }
            break;
        case kClickMove: {
            // Ask the engine where the button is; do not compute it or hunt for it. A hard-coded
            // estimate is a second implementation of a layout the engine already performed, and a
            // sweep of that region inherits the guess. WidgetScreenRect reads Slate's own cached
            // geometry, correct under any window size, UI scale or layout edit: an empty rect means
            // the button was never placed.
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
            if (size.X < 1.f || size.Y < 1.f) {
                UE_LOGE("server_browser_native: BROWSER BACK FAIL -- the X occupies %.0fx%.0f "
                        "px, so it has no hit area at all. This is a LAYOUT defect, not a "
                        "click one: no cursor position can reach it. Check BuildButton's "
                        "HorizontalBox slot against the title text's fill weight.",
                        size.X, size.Y);
                Finish();
                return;
            }
            break;
        }
        case kClickBack:
            switch (ClickStep(exitBtn, "BROWSER BACK", "the X")) {
                case Click::Waiting: return;
                case Click::Done: break;
                case Click::NoRect:
                    UE_LOGE("server_browser_native: BROWSER BACK INVALID -- the X lost its rect before the click.");
                    [[fallthrough]];
                case Click::Invalid:
                    OpenDirectConnect(nowMs);
                    g_selfCheckStep = input::kInputDirectShot;
                    return;
            }
            break;
        case kClickVerify:
            if (!ui::server_browser_native::IsOpen()) {
                UE_LOGW("server_browser_native: BROWSER BACK PASS -- a posted click "
                        "on Back closed the screen. The chrome is a real "
                        "way out, not just a drawing.");
            } else {
                PC::LostClick();
                UE_LOGE("server_browser_native: BROWSER BACK FAIL -- a full press-release was "
                        "delivered to the X, yet the screen is still open. The button draws "
                        "but does not close.");
            }
            OpenDirectConnect(nowMs);
            break;
        default:
            break;
    }
    ++g_selfCheckStep;
}

void Arm() {
    g_selfCheckStep = 0;
    g_press = Press::Idle;
}

}  // namespace ui::server_browser_selftest
