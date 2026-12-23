// ui/native_keys.cpp -- see ui/native_keys.h.

#include "ui/native_keys.h"

#include "ue_wrap/core/log.h"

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
std::atomic<bool> g_sinkNavKeys{false};           // the sink takes the list's keys and hears the caret's
std::atomic<EnterPasses> g_sinkEnterPasses{nullptr};   // says of each Enter whether it goes on to the engine
// The character message a consumed Tab, Enter or Escape still owes (its virtual-key code is the character), 0 for none. It is
// kept past the sink: the key may close the surface before its character arrives.
std::atomic<uint32_t> g_charOwed{0};
std::atomic<uint32_t> g_keysSeen{0};
std::atomic<uint32_t> g_entersPassed{0};   // Enter key-downs a modal surface let through
// The left button's presses. The window procedure writes them and runs on the game thread (gate3 measured it), as does every
// reader (the dialog's click handler and the drill's queries); the atomics only keep another reader's view whole.
std::atomic<bool>     g_leftSeen{false};   // a press has been seen
std::atomic<uint32_t> g_lastPressMs{0};    // GetMessageTime of the last press
std::atomic<uint32_t> g_burstStartMs{0};   // GetMessageTime of the press that began the current burst
std::atomic<uint32_t> g_leftPresses{0};    // presses seen
std::atomic<int32_t>  g_lastX{0};          // the last press's place, client pixels
std::atomic<int32_t>  g_lastY{0};
std::atomic<bool>     g_takingStopped{false};   // [dev] the drill's red
std::atomic<bool>     g_closedSeen{false};   // a modal of ours has closed
std::atomic<uint32_t> g_closedMs{0};         // GetTickCount at the last closing
std::atomic<uint32_t> g_tailsTaken{0};

int NavSlot(uintptr_t vk) {
    switch (vk) {
    case VK_UP: return 0;
    case VK_DOWN: return 1;
    case VK_RETURN: return 2;
    default: return -1;
    }
}

// The keys a sink set with the list's keys takes besides Escape and Enter.
bool ListKey(uintptr_t vk, ModalKey& out) {
    switch (vk) {
    case VK_TAB: out = ModalKey::Tab; return true;
    case VK_UP: out = ModalKey::Up; return true;
    case VK_DOWN: out = ModalKey::Down; return true;
    case VK_PRIOR: out = ModalKey::PageUp; return true;
    case VK_NEXT: out = ModalKey::PageDown; return true;
    default: return false;
    }
}

bool CaretKey(uintptr_t vk) { return vk == VK_LEFT || vk == VK_RIGHT || vk == VK_HOME || vk == VK_END; }

// Only a sink set with the list's keys hears it: a dialog's handler reads any key but Confirm as an answer.
void TellCaretMoved() {
    const ModalKeySink sink = g_modalSink.load(std::memory_order_acquire);
    if (sink && g_sinkNavKeys.load(std::memory_order_relaxed)) sink(ModalKey::CaretMoved);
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

void SetModalKeySink(ModalKeySink sink, bool navKeys, EnterPasses enterPasses) {
    g_sinkNavKeys.store(navKeys, std::memory_order_relaxed);
    g_sinkEnterPasses.store(enterPasses, std::memory_order_relaxed);
    g_modalSink.store(sink, std::memory_order_release);
}

uint32_t ModalKeysSeen() { return g_keysSeen.load(std::memory_order_acquire); }

uint32_t EntersPassed() { return g_entersPassed.load(std::memory_order_acquire); }

bool LeftPressSeen() { return g_leftSeen.load(std::memory_order_relaxed); }

uint32_t LeftBurstStartMs() { return g_burstStartMs.load(std::memory_order_relaxed); }

uint32_t MsSinceLeftPress() {
    if (!g_leftSeen.load(std::memory_order_relaxed)) return UINT32_MAX;
    return static_cast<uint32_t>(::GetTickCount()) - g_lastPressMs.load(std::memory_order_relaxed);
}

bool LeftClickTooSoon(uint32_t appearedMs, int32_t windowMs) {
    return !LeftPressSeen() || ComesTooSoon(LeftBurstStartMs(), appearedMs, windowMs);
}

uint32_t LeftPresses() { return g_leftPresses.load(std::memory_order_relaxed); }

void ModalClosed() {
    g_closedMs.store(static_cast<uint32_t>(::GetTickCount()), std::memory_order_relaxed);
    g_closedSeen.store(true, std::memory_order_relaxed);
}

bool PressNowWouldBeClosingTail() {
    if (!g_closedSeen.load(std::memory_order_relaxed)) return false;
    const uint32_t now = static_cast<uint32_t>(::GetTickCount());
    const uint32_t window = ::GetDoubleClickTime();
    // A press now joins the current burst, or begins its own.
    const bool joins = g_leftSeen.load(std::memory_order_relaxed) && now - g_lastPressMs.load(std::memory_order_relaxed) < window;
    const uint32_t burst = joins ? g_burstStartMs.load(std::memory_order_relaxed) : now;
    // No place is known yet, so the press is taken to lie where the last one did.
    return IsClosingTail(burst, now, g_closedMs.load(std::memory_order_relaxed), static_cast<int32_t>(window), Apart{});
}

uint32_t ClosingTailsTaken() { return g_tailsTaken.load(std::memory_order_relaxed); }

void DevStopTakingClosingTails(bool stop) { g_takingStopped.store(stop, std::memory_order_relaxed); }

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
        g_leftPresses.fetch_add(1, std::memory_order_relaxed);
        // lParam holds the client position, each half a signed 16 bits.
        const int32_t x = static_cast<int16_t>(static_cast<uint16_t>(lParam & 0xFFFF));
        const int32_t y = static_cast<int16_t>(static_cast<uint16_t>((lParam >> 16) & 0xFFFF));
        const Apart apart{x - g_lastX.exchange(x, std::memory_order_relaxed),
                          y - g_lastY.exchange(y, std::memory_order_relaxed), ::GetSystemMetrics(SM_CXDOUBLECLK),
                          ::GetSystemMetrics(SM_CYDOUBLECLK)};
        const uint32_t closed = g_closedMs.load(std::memory_order_relaxed);
        if (g_closedSeen.load(std::memory_order_relaxed) && !g_takingStopped.load(std::memory_order_relaxed) &&
            IsClosingTail(g_burstStartMs.load(std::memory_order_relaxed), now, closed,
                          static_cast<int32_t>(::GetDoubleClickTime()), apart)) {
            g_tailsTaken.fetch_add(1, std::memory_order_relaxed);
            UE_LOGI("native_keys: a press %d ms after a window of ours closed, of a click begun before it -- taken",
                    static_cast<int>(now - closed));
            return true;
        }
        TellCaretMoved();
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
        const EnterPasses enter = wParam == VK_RETURN ? g_sinkEnterPasses.load(std::memory_order_relaxed) : nullptr;
        const bool passes = sink && enter && enter();
        if (passes) g_entersPassed.fetch_add(1, std::memory_order_release);
        if (sink && fresh && !passes) sink(wParam == VK_ESCAPE ? ModalKey::Back : ModalKey::Confirm);
        if (fresh) g_keysSeen.fetch_add(1, std::memory_order_release);   // after the hand-over, so a reader sees it handed
        if (passes) return false;   // the engine's alone: nothing of ours records it
        if (sink) {
            if (g_sinkNavKeys.load(std::memory_order_relaxed)) g_charOwed.store(static_cast<uint32_t>(wParam), std::memory_order_relaxed);
            return true;
        }
    }
    if (msg == WM_CHAR && (wParam == VK_TAB || wParam == VK_RETURN || wParam == VK_ESCAPE)) {
        uint32_t owed = static_cast<uint32_t>(wParam);
        if (g_charOwed.compare_exchange_strong(owed, 0, std::memory_order_relaxed)) return true;
        return g_modalSink.load(std::memory_order_acquire) != nullptr && g_sinkNavKeys.load(std::memory_order_relaxed);
    }
    if (msg == WM_KEYDOWN) {
        const ModalKeySink sink = g_modalSink.load(std::memory_order_acquire);
        ModalKey key{};
        if (sink && g_sinkNavKeys.load(std::memory_order_relaxed) && ListKey(wParam, key)) {
            if (wParam == VK_TAB) g_charOwed.store(VK_TAB, std::memory_order_relaxed);
            sink(key);
            return true;
        }
        g_charOwed.store(0, std::memory_order_relaxed);   // a key that passes owes no character
        if (CaretKey(wParam)) TellCaretMoved();
    }
    if (wParam == VK_ESCAPE) Record(g_escape, msg, lParam);
    if (msg == WM_KEYDOWN) {
        const int slot = NavSlot(wParam);
        if (slot >= 0) g_nav[slot].fetch_add(1, std::memory_order_acq_rel);
    }
    return false;
}

}  // namespace ui::native_keys
