// ui/native_keys.cpp -- see ui/native_keys.h.

#include "ui/native_keys.h"

#include <windows.h>

#include <atomic>

namespace ui::native_keys {
namespace {

std::atomic<uint32_t> g_count{0};
std::atomic<bool>     g_held{false};       // Escape is down
std::atomic<bool>     g_released{false};   // a release edge of press g_count that no screen has taken

// lParam bit 30: the key was already down, so the message is an auto-repeat of a press already counted.
constexpr intptr_t kWasDown = 1 << 30;

}  // namespace

uint32_t PressCount() { return g_count.load(std::memory_order_acquire); }

bool EscapeDown(uint32_t& pressId) {
    pressId = g_count.load(std::memory_order_acquire);
    return g_held.load(std::memory_order_acquire) || g_released.load(std::memory_order_acquire);
}

bool TakeEscapeRelease(uint32_t& pressId) {
    if (!g_released.exchange(false, std::memory_order_acq_rel)) return false;
    pressId = g_count.load(std::memory_order_acquire);
    return true;
}

bool EscapeEdge::Take(uint32_t& pressId) {
    const bool edge = TakeEscapeRelease(pressId);
    if (!primed_) {
        primed_ = true;
        after_ = PressCount();
    }
    return edge && pressId > after_;
}

void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (msg == WM_KILLFOCUS) {
        g_held.store(false, std::memory_order_release);
        g_released.store(false, std::memory_order_release);
        return;
    }
    if (wParam != VK_ESCAPE) return;
    if (msg == WM_KEYDOWN) {
        if ((lParam & kWasDown) != 0) return;
        g_released.store(false, std::memory_order_release);
        g_count.fetch_add(1, std::memory_order_acq_rel);
        g_held.store(true, std::memory_order_release);
    } else if (msg == WM_KEYUP) {
        if (!g_held.exchange(false, std::memory_order_acq_rel)) return;
        g_released.store(true, std::memory_order_release);
    }
}

}  // namespace ui::native_keys
