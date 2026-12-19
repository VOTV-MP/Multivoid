// ui/pause_menu_state.cpp -- see ui/pause_menu_state.h.

#include "ui/pause_menu_state.h"

#include <windows.h>

#include <atomic>
#include <cstdint>

namespace ui::pause_menu_state {

namespace {
// The render-thread-readable pause-menu signal: stamped on the game thread on every pause-menu
// tick, reported open while the stamp is fresh, and auto-clearing about 250 ms after the
// pause menu stops ticking. Atomic, so the overlay reads it lock-free to keep the passive HUD
// off the native modal menu.
std::atomic<uint64_t> g_pauseTickMs{0};
}  // namespace

void NotePauseMenuTick() {
    g_pauseTickMs.store(::GetTickCount64(), std::memory_order_relaxed);
}

bool IsPauseMenuOpen() {
    // The pause menu's Tick fires every frame while it is up, so a stamp within the last 250 ms
    // means open; once it closes the stamping stops and this falls back to false. Lock-free, so it
    // is safe from the render thread and the window-procedure thread.
    const uint64_t t = g_pauseTickMs.load(std::memory_order_relaxed);
    return t != 0 && (::GetTickCount64() - t) < 250;
}

}  // namespace ui::pause_menu_state
