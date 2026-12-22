// coop/dev/cover_watch.cpp -- see coop/dev/cover_watch.h.

#include "coop/dev/cover_watch.h"

#include "ue_wrap/engine/world_identity.h"
#include "ui/join_cover.h"
#include "ui/native_surface.h"

#include <atomic>

namespace coop::dev::cover_watch {
namespace {

namespace WI = ue_wrap::world_identity;

// Written on the render thread and the game thread; read on both.
std::atomic<bool> g_counting{false};
std::atomic<uint32_t> g_presents{0};
std::atomic<uint32_t> g_uncovered{0};
std::atomic<uint32_t> g_offViewport{0};
std::atomic<uint32_t> g_firstUncovered{0};
std::atomic<bool> g_firstAfterWorld{false};
std::atomic<uint32_t> g_worlds{0};
std::atomic<bool> g_endAtMenu{false};

void OnWorldEdge() noexcept {
    if (g_counting.load(std::memory_order_relaxed) && WI::CurrentWorld())
        g_worlds.fetch_add(1, std::memory_order_relaxed);
}

// The menu world ends a way out's count: the cover goes down there.
void OnMenuWorld() noexcept {
    if (g_endAtMenu.load(std::memory_order_relaxed)) g_counting.store(false, std::memory_order_release);
}

// Counts one uncovered frame; the place of the first is kept once, whichever thread counts it.
void CountUncovered(uint32_t frame) {
    uint32_t none = 0;
    if (g_firstUncovered.compare_exchange_strong(none, frame, std::memory_order_relaxed))
        g_firstAfterWorld.store(g_worlds.load(std::memory_order_relaxed) > 0, std::memory_order_relaxed);
    g_uncovered.fetch_add(1, std::memory_order_release);
}

}  // namespace

void Start(bool endAtMenu) {
    static const bool s_listening = WI::AddWorldChangeListener(&OnWorldEdge) && WI::AddOtherListener(&OnMenuWorld);
    (void)s_listening;
    g_counting.store(false, std::memory_order_release);
    g_presents.store(0, std::memory_order_relaxed);
    g_uncovered.store(0, std::memory_order_relaxed);
    g_offViewport.store(0, std::memory_order_relaxed);
    g_firstUncovered.store(0, std::memory_order_relaxed);
    g_firstAfterWorld.store(false, std::memory_order_relaxed);
    g_worlds.store(0, std::memory_order_relaxed);
    g_endAtMenu.store(endAtMenu, std::memory_order_relaxed);
    g_counting.store(true, std::memory_order_release);
}

void Stop() { g_counting.store(false, std::memory_order_release); }

void NotePresent() {
    if (!g_counting.load(std::memory_order_acquire)) return;
    const uint32_t n = g_presents.fetch_add(1, std::memory_order_relaxed) + 1;
    if (ui::native_surface::CoverStands()) return;
    CountUncovered(n);
}

void CheckViewport() {
    if (!g_counting.load(std::memory_order_acquire)) return;
    bool inViewport = true;
    if (!ui::join_cover::ReadInViewport(inViewport) || inViewport) return;
    g_offViewport.fetch_add(1, std::memory_order_relaxed);
    CountUncovered(g_presents.load(std::memory_order_relaxed) + 1);
}

Count Read() {
    Count c;
    c.uncovered = g_uncovered.load(std::memory_order_acquire);
    c.presents = g_presents.load(std::memory_order_relaxed);
    c.offViewport = g_offViewport.load(std::memory_order_relaxed);
    c.firstUncovered = g_firstUncovered.load(std::memory_order_relaxed);
    c.firstAfterWorld = g_firstAfterWorld.load(std::memory_order_relaxed);
    c.worlds = g_worlds.load(std::memory_order_relaxed);
    return c;
}

}  // namespace coop::dev::cover_watch
