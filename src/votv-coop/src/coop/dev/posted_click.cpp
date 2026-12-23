// coop/dev/posted_click.cpp -- see coop/dev/posted_click.h.

#include "coop/dev/posted_click.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/click_trace.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>

namespace coop::dev::posted_click {
namespace {

namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;

constexpr uintptr_t kMouse = ui::native_pointer::kInjected;   // wParam of every posted mouse message

// The points of the target's rect the pointer tries, as fractions of its width and height: the centre, the centres of the
// lower, upper, left and right thirds, then the four quarter-corners.
constexpr int kGridPoints = 9;
constexpr float kGrid[kGridPoints][2] = {
    {0.5f, 0.5f},   {0.5f, 5.f / 6.f}, {0.5f, 1.f / 6.f}, {1.f / 6.f, 0.5f}, {5.f / 6.f, 0.5f},
    {0.25f, 0.25f}, {0.75f, 0.25f},    {0.25f, 0.75f},    {0.75f, 0.75f},
};
constexpr int kHoverTicks = 2;   // ticks Slate gets to update the hover after the pointer reached a point

long GridX(int k, const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz) { return static_cast<long>(tl.X + sz.X * kGrid[k][0]); }
long GridY(int k, const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz) { return static_cast<long>(tl.Y + sz.Y * kGrid[k][1]); }

// Where the game window's client area starts on the desktop; (0,0) without a window.
void ClientOrigin(long& x, long& y) {
    x = 0;
    y = 0;
    POINT o{0, 0};
    if (const HWND win = coop::dev::game_window::GameWindow(); win && ::ClientToScreen(win, &o)) {
        x = o.x;
        y = o.y;
    }
}

// Whether Slate reads the target under the pointer. A hover that cannot be read is no reading to refuse a press on: the old
// rule (the rect alone) stands, said once.
bool TargetHovered(void* widget) {
    bool hovered = false;
    if (U::WidgetIsHovered(widget, hovered)) return hovered;
    static bool said = false;
    if (!said) {
        said = true;
        UE_LOGW("posted_click: the target's hover could not be read -- aiming by its rect alone");
    }
    return true;
}

// Posts the pointer at a point of widget space, which is desktop pixels: the client origin comes off, and what is left is
// client pixels, exact at UI scale 1. The walk corrects the rest.
bool MoveToWidgetPoint(Aim& aim, long cx, long cy) {
    long ox = 0, oy = 0;
    ClientOrigin(ox, oy);
    return Move(aim, cx - ox, cy - oy);
}

const char* g_walkWhy = "";   // [dev] why the last Walk returned Wait

// Walks the pointer to (cx, cy) in widget space; on target when `widget` contains it (and, with `exact`, the pointer is
// within two pixels of that point), or, with no widget, when it is within two pixels.
Aimed Walk(Aim& aim, long cx, long cy, void* widget, bool exact = false) {
    if (!ui::native_pointer::Held()) {
        coop::dev::drill_cursor::EnsureInstalled();   // the row decides; Slate's hover then follows the held point
        ui::native_pointer::Hold();
    }
    if (!aim.posted) {
        g_walkWhy = "pointer not yet posted";
        return MoveToWidgetPoint(aim, cx, cy) ? Aimed::Wait : Aimed::NoWindow;
    }
    long px = 0, py = 0, hx = 0, hy = 0;
    g_walkWhy = "pointer not arrived at the posted point";
    if (!ui::native_pointer::Client(px, py) || px != aim.x || py != aim.y) return Aimed::Wait;   // not delivered yet
    if (!NS::CursorInWidgetSpace(hx, hy)) {
        g_walkWhy = "the cursor could not be converted to widget space";
        return Aimed::Wait;
    }
    const bool near2 = std::labs(hx - cx) <= 2 && std::labs(hy - cy) <= 2;
    const bool on = widget ? NS::WidgetContains(widget, hx, hy) && (!exact || near2) : near2;
    if (on) return Aimed::On;
    Move(aim, aim.x + (cx - hx), aim.y + (cy - hy));
    g_walkWhy = "pointer corrected toward the point";
    return Aimed::Wait;
}

constexpr float kRectTol = 0.5f;   // pixels: the widget's rect between two reads that are the same rect

bool SameRect(const Aim& aim, const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz) {
    return aim.haveRect && std::fabs(tl.X - aim.rectX) <= kRectTol && std::fabs(tl.Y - aim.rectY) <= kRectTol &&
           std::fabs(sz.X - aim.rectW) <= kRectTol && std::fabs(sz.Y - aim.rectH) <= kRectTol;
}

// The game window's client size in pixels; false without a window.
bool ClientSize(long& w, long& h) {
    const HWND win = coop::dev::game_window::GameWindow();
    RECT cr{};
    if (!win || !::GetClientRect(win, &cr)) return false;
    w = cr.right - cr.left;
    h = cr.bottom - cr.top;
    return true;
}

// The viewport Slate lays out at is the client the window shows, within a pixel; a read that fails is not a match.
bool ViewportIsClient(long cw, long ch) {
    ue_wrap::FVector2D vp{};
    return cw > 0 && ch > 0 && ue_wrap::engine::GetViewportSize(vp) && std::fabs(vp.X - static_cast<float>(cw)) <= 1.f &&
           std::fabs(vp.Y - static_cast<float>(ch)) <= 1.f;
}

bool g_toldActive = false;   // the game was told it is the active application, and not yet told the truth again

// Slate gives a pressed button the mouse only while it believes its application active (FSlateApplication::bAppIsActive, set by
// WM_ACTIVATEAPP alone), and a release completes a click only for a button that holds the mouse. With another window in front the
// game is told it is active for the length of the press; no window comes to the front and the person's cursor stays theirs. The
// release is followed by the truth, so the game never captures or locks the real cursor on the strength of it. The one exception is
// a click on a combo: Slate closes every open list when its application goes inactive, so the truth waits for the release of the
// click that follows, the one on the list.
//
// Being told can take the hover off the target, and a release completes a click only on a hovered button: 3 of 7 presses sent
// right behind the word were lost so. True when the word was sent now, and the target has to be aimed at again.
bool TellActive() {
    const HWND w = coop::dev::game_window::GameWindow();
    if (g_toldActive || !w || ::GetForegroundWindow() == w) return false;
    g_toldActive = ::PostMessageW(w, WM_ACTIVATEAPP, TRUE, 0) != 0;
    return g_toldActive;
}

void TellTruth() {
    if (!g_toldActive) return;
    g_toldActive = false;
    const HWND w = coop::dev::game_window::GameWindow();
    if (w && ::GetForegroundWindow() != w) ::PostMessageW(w, WM_ACTIVATEAPP, FALSE, 0);
}

// The red arm: the first button-down of the run is never posted, as a press Slate did not take. Latched, so one press is lost.
bool DropsThisPress() {
    static const bool armed = coop::config::ResolveFlag(::coop::config_registry::rows::drill_drop_first_press);
    static bool dropped = false;
    if (!armed || dropped) return false;
    dropped = true;
    UE_LOGW("posted_click: drill_drop_first_press: the first button-down of the run is not posted");
    return true;
}


// The red arm of coop/dev/click_trace: the first press of the run that landed is disturbed once, before its release is posted.
void DisturbOnce() {
    static const std::string how = coop::config::ResolveEnum(::coop::config_registry::rows::drill_disturb_click);
    static bool done = false;
    if (done || how == "off") return;
    done = true;
    const HWND w = coop::dev::game_window::GameWindow();
    bool sent = false;
    if (how == "capture") sent = ::ReleaseCapture() != 0;
    else if (how == "leave") sent = ::PostMessageW(w, WM_MOUSELEAVE, 0, 0) != 0;
    else if (how == "move") sent = ::PostMessageW(w, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(1, 1)) != 0;
    else if (how == "deactivate") sent = ::PostMessageW(w, WM_ACTIVATEAPP, FALSE, 0) != 0;
    UE_LOGW("posted_click: drill_disturb_click: %s between the press and the release, sent=%d", how.c_str(), sent ? 1 : 0);
}

// [dev] why the last Wait of AimBody waited; read by AimAtWidget when a run of Waits passes 2 s.
const char* g_why = "";
char        g_whyBuf[160];

Aimed Waiting(const char* why) {
    g_why = why;
    return Aimed::Wait;
}

void LogHovered(void* ctx, void* obj, int32_t) {
    int& shown = *static_cast<int*>(ctx);
    bool hovered = false;
    if (shown >= 8 || !ue_wrap::umg::WidgetIsHovered(obj, hovered) || !hovered) return;
    ++shown;
    ue_wrap::FVector2D tl{}, sz{};
    const bool rect = ue_wrap::umg::WidgetScreenRect(obj, tl, sz);
    const std::optional<uint8_t> vis = ue_wrap::umg::WidgetVisibility(obj);
    UE_LOGI("posted_click: covered by %ls %ls: visibility %d, rect %.0f,%.0f %.0fx%.0f", ue_wrap::reflection::ClassNameOf(obj).c_str(),
            ue_wrap::reflection::ToString(ue_wrap::reflection::NameOf(obj)).c_str(), vis ? static_cast<int>(*vis) : -1,
            rect ? tl.X : 0.f, rect ? tl.Y : 0.f, rect ? sz.X : 0.f, rect ? sz.Y : 0.f);
}

// [dev] The Covered verdict said nothing of what covered. One walk of the live widgets, once per aim (a dev instrument, never
// in a steady state): the target's own reading, then every widget that reads hovered, at most eight.
void LogCover(const Aim& aim, void* widget) {
    ue_wrap::FVector2D tl{}, sz{};
    const bool rect = ue_wrap::umg::WidgetScreenRect(widget, tl, sz);
    bool hovered = false;
    const bool haveHover = ue_wrap::umg::WidgetIsHovered(widget, hovered);
    const std::optional<uint8_t> vis = ue_wrap::umg::WidgetVisibility(widget);
    UE_LOGW("posted_click: covered: target %ls %ls visibility %d, IsHovered %d, rect %.0f,%.0f %.0fx%.0f, pointer at client (%ld,%ld)",
            ue_wrap::reflection::ClassNameOf(widget).c_str(), ue_wrap::reflection::ToString(ue_wrap::reflection::NameOf(widget)).c_str(),
            vis ? static_cast<int>(*vis) : -1, haveHover ? (hovered ? 1 : 0) : -1, rect ? tl.X : 0.f, rect ? tl.Y : 0.f,
            rect ? sz.X : 0.f, rect ? sz.Y : 0.f, aim.x, aim.y);
    int shown = 0;
    void* const base = ue_wrap::reflection::FindClass(L"Widget");
    if (base) ue_wrap::object_index::ForEachInstanceOfKind(base, &LogHovered, &shown);
    if (shown == 0) UE_LOGW("posted_click: covered: no live widget reads hovered");
}
}  // namespace

bool Move(Aim& aim, long x, long y) {
    aim.x = x;
    aim.y = y;
    aim.posted = true;
    return coop::dev::game_window::PostMouse(WM_MOUSEMOVE, static_cast<int>(x), static_cast<int>(y), kMouse);
}

namespace {

Aimed AimBody(Aim& aim, void* widget) {
    if (aim.grid >= kGridPoints) return Aimed::Covered;
    ue_wrap::FVector2D tl{}, sz{};
    if (!widget || !U::WidgetScreenRect(widget, tl, sz)) return Waiting("no widget rect to read");
    if (sz.X < 1.f || sz.Y < 1.f) {   // not laid out yet
        std::snprintf(g_whyBuf, sizeof(g_whyBuf), "rect under 1 px (%.1fx%.1f)", sz.X, sz.Y);
        return Waiting(g_whyBuf);
    }
    long cw = 0, ch = 0;
    const bool haveClient = ClientSize(cw, ch);
    const bool settled = SameRect(aim, tl, sz) && haveClient && cw == aim.clientW && ch == aim.clientH;
    aim.haveRect = true;
    aim.rectX = tl.X;
    aim.rectY = tl.Y;
    aim.rectW = sz.X;
    aim.rectH = sz.Y;
    aim.clientW = haveClient ? cw : -1;
    aim.clientH = haveClient ? ch : -1;
    const Aimed a = Walk(aim, GridX(aim.grid, tl, sz), GridY(aim.grid, tl, sz), widget, aim.grid > 0);
    if (a != Aimed::On) {
        aim.hoverTicks = 0;
        return a == Aimed::Wait ? Waiting(g_walkWhy) : a;
    }
    if (!settled) {
        aim.hoverTicks = 0;
        return Waiting("rect unsettled between two reads");
    }
    if (!ViewportIsClient(cw, ch)) {
        aim.hoverTicks = 0;
        return Waiting("viewport size differs from the window's client");
    }
    if (!TargetHovered(widget)) {
        // Slate reads another widget under this point (a window frame drawn above the target's edge): after the hover had its
        // ticks to update, the next point of the grid.
        if (++aim.hoverTicks < kHoverTicks) return Waiting("the target reads unhovered; giving Slate its ticks");
        aim.hoverTicks = 0;
        if (++aim.grid >= kGridPoints) {
            if (!aim.loggedCover) {
                aim.loggedCover = true;
                LogCover(aim, widget);
            }
            TellTruth();   // no press follows
            return Aimed::Covered;
        }
        return MoveToWidgetPoint(aim, GridX(aim.grid, tl, sz), GridY(aim.grid, tl, sz)) ? Waiting("pointer moving to the next grid point")
                                                                                        : Aimed::NoWindow;
    }
    if (!aim.loggedOn) {
        aim.loggedOn = true;
        UE_LOGI("posted_click: on target at client (%ld,%ld) of %ldx%ld", aim.x, aim.y, cw, ch);
        if (aim.grid > 0)
            UE_LOGI("posted_click: the centre of %ls is covered; on target at grid point %d",
                    ue_wrap::reflection::ClassNameOf(widget).c_str(), aim.grid);
    }
    return Aimed::On;
}

}  // namespace

Aimed AimAtWidget(Aim& aim, void* widget) {
    g_why = "";
    const Aimed a = AimBody(aim, widget);
    if (a != Aimed::Wait) {
        aim.waitSince = 0;
        return a;
    }
    const uint64_t now = ::GetTickCount64();
    if (aim.waitSince == 0) {
        aim.waitSince = now;
    } else if (now - aim.waitSince > 2000 && !aim.loggedWait) {
        aim.loggedWait = true;
        UE_LOGW("posted_click: still waiting after 2 s (target %p, grid point %d): %s", widget, aim.grid, g_why);
    }
    return a;
}

bool StillOn(Aim& aim, void* widget) {
    ue_wrap::FVector2D tl{}, sz{};
    long cw = 0, ch = 0;
    const bool clientSame = ClientSize(cw, ch) && cw == aim.clientW && ch == aim.clientH;
    const bool rectSame = widget && U::WidgetScreenRect(widget, tl, sz) && SameRect(aim, tl, sz) && clientSame;
    if (rectSame && TargetHovered(widget)) return true;
    if (rectSame) {
        UE_LOGI("posted_click: the target no longer reads hovered at client (%ld,%ld) -- aiming again", aim.x, aim.y);
        aim.haveRect = false;
        aim.loggedOn = false;
        aim.hoverTicks = 0;
        return false;
    }
    UE_LOGI("posted_click: the widget's rect or the window moved after the aim settled (was %.1f,%.1f %.1fx%.1f in %ldx%ld,"
            " now %.1f,%.1f %.1fx%.1f in %ldx%ld) -- aiming again", aim.rectX, aim.rectY, aim.rectW, aim.rectH, aim.clientW,
            aim.clientH, tl.X, tl.Y, sz.X, sz.Y, cw, ch);
    aim.haveRect = false;
    aim.loggedOn = false;
    return false;
}

bool MoveToWindowCentre(Aim& aim) {
    long w = 0, h = 0;
    if (!ClientSize(w, h)) return false;
    if (!ui::native_pointer::Held()) {
        coop::dev::drill_cursor::EnsureInstalled();
        ui::native_pointer::Hold();
    }
    return Move(aim, w / 2, h / 2);
}

void Release() { ui::native_pointer::Release(); }

Aimed AimAtPoint(Aim& aim, float widgetX, float widgetY) {
    return Walk(aim, static_cast<long>(widgetX), static_cast<long>(widgetY), nullptr);
}

void Forget(Aim& aim) {
    aim.posted = false;
    aim.haveRect = false;
    aim.loggedOn = false;
    aim.grid = 0;
    aim.hoverTicks = 0;
    aim.upGone = false;
    aim.loggedCover = false;
    aim.loggedWait = false;
    aim.waitSince = 0;
}

Pressed PostDown(Aim& aim, void* widget) {
    if (ui::native_keys::PressNowWouldBeClosingTail()) return Pressed::Moved;   // the window procedure could take it
    if (widget && !StillOn(aim, widget)) return Pressed::Moved;
    if (TellActive() && widget) return Pressed::Moved;   // the next aim reads the hover the game has as the active application
    aim.pressTicks = 0;
    coop::dev::click_trace::Begin(widget);
    aim.opensList = widget && ue_wrap::reflection::ClassNameOf(widget) == L"ComboBoxString";
    if (DropsThisPress()) return Pressed::Sent;
    return coop::dev::game_window::PostMouse(WM_LBUTTONDOWN, static_cast<int>(aim.x), static_cast<int>(aim.y),
                                             kMouse | MK_LBUTTON)
               ? Pressed::Sent
               : Pressed::NoWindow;
}

bool PostUp(const Aim& aim) {
    const bool sent = coop::dev::game_window::PostMouse(WM_LBUTTONUP, static_cast<int>(aim.x), static_cast<int>(aim.y), kMouse);
    if (!aim.opensList) TellTruth();
    return sent;
}

Landing AwaitPress(Aim& aim, void* widget, const char* what) {
    static const bool openLoop = coop::config::ResolveFlag(::coop::config_registry::rows::drill_press_open_loop);
    if (openLoop || !widget) return Landing::Landed;
    bool pressed = false;
    if (!U::ButtonIsPressed(widget, pressed)) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGW("posted_click: %ls has no press state to read -- its press is not checked",
                    ue_wrap::reflection::ClassNameOf(widget).c_str());
        }
        return Landing::Landed;
    }
    if (pressed) {
        aim.pressAttempts = 0;
        coop::dev::click_trace::Landed();
        DisturbOnce();
        return Landing::Landed;
    }
    if (++aim.pressTicks < kPressTicks) return Landing::Wait;
    TellTruth();   // no release follows a press that did not register
    const int attempt = ++aim.pressAttempts;
    if (attempt >= kPressAttempts) {
        UE_LOGW("posted_click: press %d did not register on %s; giving up", attempt, what);
        aim.pressAttempts = 0;
        return Landing::GaveUp;
    }
    UE_LOGW("posted_click: press %d did not register on %s; re-aiming", attempt, what);
    aim.haveRect = false;
    aim.loggedOn = false;
    aim.grid = 0;
    aim.hoverTicks = 0;
    aim.upGone = false;
    return Landing::Lost;
}

bool ClickHandled(Aim& aim) {
    if (!aim.upGone) {
        MSG m;
        const HWND w = coop::dev::game_window::GameWindow();
        if (!w || ::PeekMessageW(&m, w, WM_LBUTTONUP, WM_LBUTTONUP, PM_NOREMOVE) != 0) return false;
        aim.upGone = true;
        aim.drain = ue_wrap::game_thread::DrainSerial();
        return false;
    }
    return ue_wrap::game_thread::DrainSerial() > aim.drain;
}

const char* LostClick(bool effectMissing) { return coop::dev::click_trace::Tell(effectMissing); }

}  // namespace coop::dev::posted_click
