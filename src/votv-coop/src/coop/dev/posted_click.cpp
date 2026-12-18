// coop/dev/posted_click.cpp -- see coop/dev/posted_click.h.

#include "coop/dev/posted_click.h"

#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <cstdlib>

namespace coop::dev::posted_click {
namespace {

namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;

constexpr uintptr_t kMouse = ui::native_pointer::kInjected;   // wParam of every posted mouse message

// Walks the pointer to (cx, cy) in widget space; on target when `widget` contains it, or, with no widget, when it is
// within two pixels.
Aimed Walk(Aim& aim, long cx, long cy, void* widget) {
    if (!ui::native_pointer::Held()) {
        coop::dev::drill_cursor::EnsureInstalled();   // the row decides; Slate's hover then follows the held point
        ui::native_pointer::Hold();
    }
    if (!aim.posted) {
        // The first guess takes widget space for client pixels, exact at UI scale 1.
        return Move(aim, cx, cy) ? Aimed::Wait : Aimed::NoWindow;
    }
    long px = 0, py = 0, hx = 0, hy = 0;
    if (!ui::native_pointer::Client(px, py) || px != aim.x || py != aim.y) return Aimed::Wait;   // not delivered yet
    if (!NS::CursorInWidgetSpace(hx, hy)) return Aimed::Wait;
    const bool on = widget ? NS::WidgetContains(widget, hx, hy)
                           : (std::labs(hx - cx) <= 2 && std::labs(hy - cy) <= 2);
    if (on) return Aimed::On;
    Move(aim, aim.x + (cx - hx), aim.y + (cy - hy));
    return Aimed::Wait;
}

}  // namespace

bool Move(Aim& aim, long x, long y) {
    aim.x = x;
    aim.y = y;
    aim.posted = true;
    return coop::dev::game_window::PostMouse(WM_MOUSEMOVE, static_cast<int>(x), static_cast<int>(y), kMouse);
}

Aimed AimAtWidget(Aim& aim, void* widget) {
    ue_wrap::FVector2D tl{}, sz{};
    if (!widget || !U::WidgetScreenRect(widget, tl, sz) || sz.X < 1.f || sz.Y < 1.f) return Aimed::Wait;   // not laid out yet
    return Walk(aim, static_cast<long>(tl.X + sz.X * 0.5f), static_cast<long>(tl.Y + sz.Y * 0.5f), widget);
}

Aimed AimAtPoint(Aim& aim, float widgetX, float widgetY) {
    return Walk(aim, static_cast<long>(widgetX), static_cast<long>(widgetY), nullptr);
}

void Forget(Aim& aim) {
    aim.posted = false;
    aim.upGone = false;
    aim.downGone = false;
}

bool PostDown(const Aim& aim) {
    return coop::dev::game_window::PostMouse(WM_LBUTTONDOWN, static_cast<int>(aim.x), static_cast<int>(aim.y),
                                             kMouse | MK_LBUTTON);
}

bool PostUp(const Aim& aim) {
    return coop::dev::game_window::PostMouse(WM_LBUTTONUP, static_cast<int>(aim.x), static_cast<int>(aim.y), kMouse);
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

bool PressHandled(Aim& aim) {
    if (!aim.downGone) {
        MSG m;
        const HWND w = coop::dev::game_window::GameWindow();
        if (!w || ::PeekMessageW(&m, w, WM_LBUTTONDOWN, WM_LBUTTONDOWN, PM_NOREMOVE) != 0) return false;
        aim.downGone = true;
        aim.downDrain = ue_wrap::game_thread::DrainSerial();
        return false;
    }
    return ue_wrap::game_thread::DrainSerial() > aim.downDrain;
}

}  // namespace coop::dev::posted_click
