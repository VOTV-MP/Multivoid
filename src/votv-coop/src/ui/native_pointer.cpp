// ui/native_pointer.cpp -- see ui/native_pointer.h.

#include "ui/native_pointer.h"

#include <windows.h>

#include <atomic>

namespace ui::native_pointer {
namespace {

std::atomic<bool> g_held{false};
std::atomic<bool> g_have{false};   // a mouse message has arrived since Hold
std::atomic<long> g_x{0};
std::atomic<long> g_y{0};
std::atomic<void (*)(unsigned, uintptr_t, intptr_t)> g_watcher{nullptr};

}  // namespace

bool Client(long& x, long& y) {
    if (g_held.load(std::memory_order_acquire)) {
        if (!g_have.load(std::memory_order_acquire)) return false;
        x = g_x.load(std::memory_order_relaxed);
        y = g_y.load(std::memory_order_relaxed);
        return true;
    }
    POINT c{};
    if (!::GetCursorPos(&c)) return false;
    if (HWND hwnd = ::GetActiveWindow()) ::ScreenToClient(hwnd, &c);
    x = c.x;
    y = c.y;
    return true;
}

void Hold() {
    g_have.store(false, std::memory_order_relaxed);
    g_held.store(true, std::memory_order_release);
}

void Release() { g_held.store(false, std::memory_order_release); }

bool Held() { return g_held.load(std::memory_order_acquire); }

void SetWatcher(void (*fn)(unsigned, uintptr_t, intptr_t)) { g_watcher.store(fn, std::memory_order_release); }

void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (!g_held.load(std::memory_order_acquire)) return;
    if (auto* const watcher = g_watcher.load(std::memory_order_acquire)) watcher(msg, wParam, lParam);
    if (msg != WM_MOUSEMOVE && msg != WM_LBUTTONDOWN && msg != WM_LBUTTONUP) return;
    if ((wParam & kInjected) == 0) return;
    g_x.store(static_cast<short>(LOWORD(lParam)), std::memory_order_relaxed);
    g_y.store(static_cast<short>(HIWORD(lParam)), std::memory_order_relaxed);
    g_have.store(true, std::memory_order_release);
}

}  // namespace ui::native_pointer
