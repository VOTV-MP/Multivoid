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

GetCursorPosFn    g_trampoline = nullptr;
std::atomic<bool> g_answered{false};   // the one-time "answered a held point" line
bool              g_installed = false;

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::drill_cursor);
    return s;
}

// Any thread: reads native_pointer's atomics and the window handle, calls no engine function, and logs only the first
// held answer. Not held, Held() ends the test and Client is never called. Only a Release between Held() and Client makes
// Client call ::GetCursorPos itself, which re-enters this detour once, with Held() false, and passes through to the
// trampoline: one level deep, so there is no recursion.
BOOL WINAPI Detour(LPPOINT out) {
    long cx = 0, cy = 0;
    if (out && ui::native_pointer::Held() && ui::native_pointer::Client(cx, cy)) {
        if (HWND hwnd = coop::dev::game_window::GameWindow()) {
            POINT p{cx, cy};
            if (::ClientToScreen(hwnd, &p)) {
                *out = p;
                if (!g_answered.exchange(true, std::memory_order_relaxed))
                    UE_LOGW("drill_cursor: first answer from the held drill pointer: client (%ld,%ld) -> screen (%ld,%ld)",
                            cx, cy, p.x, p.y);
                return TRUE;
            }
        }
    }
    return g_trampoline(out);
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
    UE_LOGW("drill_cursor: installed on user32!GetCursorPos");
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
