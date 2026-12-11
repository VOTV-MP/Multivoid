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
std::atomic<bool> g_down{false};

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

bool LeftDown() {
    if (g_held.load(std::memory_order_acquire)) return g_down.load(std::memory_order_relaxed);
    return (::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
}

void Hold() {
    g_have.store(false, std::memory_order_relaxed);
    g_down.store(false, std::memory_order_relaxed);
    g_held.store(true, std::memory_order_release);
}

void Release() { g_held.store(false, std::memory_order_release); }

bool Held() { return g_held.load(std::memory_order_acquire); }

void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (!g_held.load(std::memory_order_acquire)) return;
    if (msg != WM_MOUSEMOVE && msg != WM_LBUTTONDOWN && msg != WM_LBUTTONUP) return;
    if ((wParam & kInjected) == 0) return;
    g_x.store(static_cast<short>(LOWORD(lParam)), std::memory_order_relaxed);
    g_y.store(static_cast<short>(HIWORD(lParam)), std::memory_order_relaxed);
    if (msg == WM_LBUTTONDOWN) g_down.store(true, std::memory_order_relaxed);
    if (msg == WM_LBUTTONUP) g_down.store(false, std::memory_order_relaxed);
    g_have.store(true, std::memory_order_release);
}

}  // namespace ui::native_pointer
