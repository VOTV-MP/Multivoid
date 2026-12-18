// ui/native_keys.cpp -- see ui/native_keys.h.

#include "ui/native_keys.h"

#include <windows.h>

#include <atomic>

namespace ui::native_keys {
namespace {

// One key's press record: the presses counted, whether it is down, and a release edge no screen has taken.
struct Key {
    std::atomic<uint32_t> count{0};
    std::atomic<bool>     held{false};
    std::atomic<bool>     released{false};   // a release edge of press `count` that no screen has taken
};

Key g_escape;
Key g_tab;

// lParam bit 30: the key was already down, so the message is an auto-repeat of a press already counted.
constexpr intptr_t kWasDown = 1 << 30;

bool Down(const Key& k, uint32_t& pressId) {
    pressId = k.count.load(std::memory_order_acquire);
    return k.held.load(std::memory_order_acquire) || k.released.load(std::memory_order_acquire);
}

bool TakeRelease(Key& k, uint32_t& pressId) {
    if (!k.released.exchange(false, std::memory_order_acq_rel)) return false;
    pressId = k.count.load(std::memory_order_acquire);
    return true;
}

void Record(Key& k, unsigned msg, intptr_t lParam) {
    if (msg == WM_KEYDOWN) {
        if ((lParam & kWasDown) != 0) return;
        k.released.store(false, std::memory_order_release);
        k.count.fetch_add(1, std::memory_order_acq_rel);
        k.held.store(true, std::memory_order_release);
    } else if (msg == WM_KEYUP) {
        if (!k.held.exchange(false, std::memory_order_acq_rel)) return;
        k.released.store(true, std::memory_order_release);
    }
}

void Drop(Key& k) {
    k.held.store(false, std::memory_order_release);
    k.released.store(false, std::memory_order_release);
}

}  // namespace

uint32_t PressCount() { return g_escape.count.load(std::memory_order_acquire); }

bool EscapeDown(uint32_t& pressId) { return Down(g_escape, pressId); }

bool TakeEscapeRelease(uint32_t& pressId) { return TakeRelease(g_escape, pressId); }

bool TakeTabRelease(uint32_t& pressId) { return TakeRelease(g_tab, pressId); }

uint32_t TabPressCount() { return g_tab.count.load(std::memory_order_acquire); }

bool PressEdge::TakeFrom(bool edge, uint32_t pressId, uint32_t count) {
    if (!primed_) {
        primed_ = true;
        after_ = count;
    }
    return edge && pressId > after_;
}

bool EscapeEdge::Take(uint32_t& pressId) {
    const bool edge = TakeEscapeRelease(pressId);
    return TakeFrom(edge, pressId, PressCount());
}

bool TabEdge::Take(uint32_t& pressId) {
    const bool edge = TakeTabRelease(pressId);
    return TakeFrom(edge, pressId, TabPressCount());
}

void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (msg == WM_KILLFOCUS) {
        Drop(g_escape);
        Drop(g_tab);
        return;
    }
    if (wParam == VK_ESCAPE) Record(g_escape, msg, lParam);
    else if (wParam == VK_TAB) Record(g_tab, msg, lParam);
}

}  // namespace ui::native_keys
