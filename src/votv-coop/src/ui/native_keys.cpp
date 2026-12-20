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

std::atomic<int> g_nav[3];   // Up, Down, Enter: key-down messages not yet taken

std::atomic<ModalKeySink> g_modalSink{nullptr};   // set while a modal native surface with a key handler is up
std::atomic<uint32_t> g_keysSeen{0};
// The left button's presses. The window procedure writes them and runs on the game thread (gate3 measured it), as does every
// reader (the dialog's click handler and the drill's queries); the atomics only keep another reader's view whole.
std::atomic<bool>     g_leftSeen{false};   // a press has been seen
std::atomic<uint32_t> g_lastPressMs{0};    // GetMessageTime of the last press
std::atomic<uint32_t> g_burstStartMs{0};   // GetMessageTime of the press that began the current burst

int NavSlot(uintptr_t vk) {
    switch (vk) {
    case VK_UP: return 0;
    case VK_DOWN: return 1;
    case VK_RETURN: return 2;
    default: return -1;
    }
}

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

bool EscapeEdge::Take(uint32_t& pressId) {
    const bool edge = TakeEscapeRelease(pressId);
    if (!primed_) {
        primed_ = true;
        after_ = PressCount();
    }
    return edge && pressId > after_;
}

int TakeNav(Nav key) { return g_nav[static_cast<int>(key)].exchange(0, std::memory_order_acq_rel); }

void ResetNav() {
    for (auto& n : g_nav) n.store(0, std::memory_order_release);
}

void SetModalKeySink(ModalKeySink sink) { g_modalSink.store(sink, std::memory_order_release); }

uint32_t ModalKeysSeen() { return g_keysSeen.load(std::memory_order_acquire); }

bool LeftPressSeen() { return g_leftSeen.load(std::memory_order_relaxed); }

uint32_t LeftBurstStartMs() { return g_burstStartMs.load(std::memory_order_relaxed); }

uint32_t MsSinceLeftPress() {
    if (!g_leftSeen.load(std::memory_order_relaxed)) return UINT32_MAX;
    return static_cast<uint32_t>(::GetTickCount()) - g_lastPressMs.load(std::memory_order_relaxed);
}

bool OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
        // The time the message carries is the time of the press, not of the moment this procedure handles it: a press made
        // before a hitch and handled after it still reads as made before.
        const uint32_t now = static_cast<uint32_t>(::GetMessageTime());
        const uint32_t gap = now - g_lastPressMs.load(std::memory_order_relaxed);   // unsigned: the clock may wrap
        if (!g_leftSeen.load(std::memory_order_relaxed) || gap >= ::GetDoubleClickTime())
            g_burstStartMs.store(now, std::memory_order_relaxed);
        g_lastPressMs.store(now, std::memory_order_relaxed);
        g_leftSeen.store(true, std::memory_order_relaxed);
        return false;
    }
    if (msg == WM_KILLFOCUS) {
        Drop(g_escape);
        return false;
    }
    // A modal surface owns Escape and Enter while it shows: the key-down is its alone, so the screens beneath do not record
    // it and the game never sees it (an Escape that closed a dialog must not also close the browser or open the pause menu).
    if (msg == WM_KEYDOWN && (wParam == VK_ESCAPE || wParam == VK_RETURN)) {
        const ModalKeySink sink = g_modalSink.load(std::memory_order_acquire);
        const bool fresh = (lParam & kWasDown) == 0;
        if (sink && fresh) sink(wParam == VK_ESCAPE ? ModalKey::Back : ModalKey::Confirm);
        if (fresh) g_keysSeen.fetch_add(1, std::memory_order_release);   // after the hand-over, so a reader sees it handed
        if (sink) return true;
    }
    if (wParam == VK_ESCAPE) Record(g_escape, msg, lParam);
    if (msg == WM_KEYDOWN) {
        const int slot = NavSlot(wParam);
        if (slot >= 0) g_nav[slot].fetch_add(1, std::memory_order_acq_rel);
    }
    return false;
}

}  // namespace ui::native_keys
