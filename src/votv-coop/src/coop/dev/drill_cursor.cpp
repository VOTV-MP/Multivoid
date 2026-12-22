// coop/dev/drill_cursor.cpp -- see coop/dev/drill_cursor.h for WHY.

#include "coop/dev/drill_cursor.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"
#include "ui/native_pointer.h"

#include <windows.h>

#include <atomic>

namespace coop::dev::drill_cursor {
namespace {

using GetCursorPosFn = BOOL(WINAPI*)(LPPOINT);
using WindowFromPointFn = HWND(WINAPI*)(POINT);

GetCursorPosFn    g_trampoline = nullptr;
WindowFromPointFn g_windowTrampoline = nullptr;
std::atomic<bool> g_uncovered{false};  // the one-time "another window lay over the held point" line
std::atomic<bool> g_answered{false};   // the one-time "answered a held point" line
bool              g_installed = false;

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::drill_cursor);
    return s;
}

// The held point in screen pixels; false when no drill holds one.
bool HeldPoint(HWND& window, POINT& p) {
    long cx = 0, cy = 0;
    if (!ui::native_pointer::Held() || !ui::native_pointer::Client(cx, cy)) return false;
    window = coop::dev::game_window::GameWindow();
    p = POINT{cx, cy};
    return window && ::ClientToScreen(window, &p);
}

// Any thread: reads native_pointer's atomics and the window handle, calls no engine function, and logs only the first
// held answer. Not held, Held() ends the test and Client is never called. Only a Release between Held() and Client makes
// Client call ::GetCursorPos itself, which re-enters this detour once, with Held() false, and passes through to the
// trampoline: one level deep, so there is no recursion.
BOOL WINAPI Detour(LPPOINT out) {
    HWND window = nullptr;
    POINT p{};
    if (!out || !HeldPoint(window, p)) return g_trampoline(out);
    *out = p;
    if (!g_answered.exchange(true, std::memory_order_relaxed))
        UE_LOGW("drill_cursor: first answer from the held drill pointer: screen (%ld,%ld)", p.x, p.y);
    return TRUE;
}

// The engine asks which window lies under the cursor before it hovers anything, and a window of the person's over the held
// point answered for the game. At the held point the game's own window is the answer; anywhere else the OS's.
HWND WINAPI WindowDetour(POINT at) {
    const HWND real = g_windowTrampoline(at);
    HWND window = nullptr;
    POINT p{};
    if (!HeldPoint(window, p) || p.x != at.x || p.y != at.y || real == window) return real;
    if (!g_uncovered.exchange(true, std::memory_order_relaxed))
        UE_LOGW("drill_cursor: another window lay over the held pointer at screen (%ld,%ld): the game is told its own", at.x, at.y);
    return window;
}

}  // namespace

void EnsureInstalled() {
    if (!Armed()) return;
    static bool latched = false;
    if (latched) return;
    latched = true;   // a failed install is not retried
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    void* target = user32 ? reinterpret_cast<void*>(::GetProcAddress(user32, "GetCursorPos")) : nullptr;
    if (!target) {
        UE_LOGE("[drill_cursor] user32!GetCursorPos did not resolve; the drill pointer stays invisible to Slate");
        return;
    }
    if (!ue_wrap::hook::Install(target, reinterpret_cast<void*>(&Detour), reinterpret_cast<void**>(&g_trampoline))) {
        UE_LOGE("[drill_cursor] the GetCursorPos detour did not install");
        return;
    }
    g_installed = true;
    void* const under = reinterpret_cast<void*>(::GetProcAddress(user32, "WindowFromPoint"));
    if (!under || !ue_wrap::hook::Install(under, reinterpret_cast<void*>(&WindowDetour), reinterpret_cast<void**>(&g_windowTrampoline)))
        UE_LOGE("[drill_cursor] the WindowFromPoint detour did not install; a window over the game's takes the hover");
    UE_LOGW("drill_cursor: installed on user32!GetCursorPos and WindowFromPoint");
}

bool Installed() { return g_installed; }

bool RealPosition(long& x, long& y) {
    POINT p{};
    if (!(g_installed ? g_trampoline(&p) : ::GetCursorPos(&p))) return false;
    x = p.x;
    y = p.y;
    return true;
}

}  // namespace coop::dev::drill_cursor
