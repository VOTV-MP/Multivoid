// coop/dev/frame_gaps.cpp -- see coop/dev/frame_gaps.h.

#include "coop/dev/frame_gaps.h"

#include <windows.h>

#include <atomic>

namespace coop::dev::frame_gaps {
namespace {

constexpr uint64_t kRing = 1u << 15;  // a power of two

std::atomic<bool> g_on{false};
std::atomic<uint64_t> g_n{0};         // gaps recorded; written by the render thread alone
std::atomic<uint64_t> g_lastTicks{0};  // QPC of the previous present; 0: none since Start
std::atomic<float> g_ring[kRing];

double TicksToMs(uint64_t ticks) {
    static const double s_msPerTick = [] {
        LARGE_INTEGER f{};
        return ::QueryPerformanceFrequency(&f) && f.QuadPart > 0 ? 1000.0 / static_cast<double>(f.QuadPart) : 0.0;
    }();
    return static_cast<double>(ticks) * s_msPerTick;
}

}  // namespace

void Start() {
    g_lastTicks.store(0, std::memory_order_relaxed);
    g_on.store(true, std::memory_order_release);
}

void Stop() { g_on.store(false, std::memory_order_release); }

uint64_t Serial() { return g_n.load(std::memory_order_acquire); }

bool Read(uint64_t from, uint64_t to, std::vector<float>& out) {
    if (to < from || to > Serial() || Serial() - from > kRing) return false;
    const size_t before = out.size();
    out.reserve(before + static_cast<size_t>(to - from));
    for (uint64_t s = from; s < to; ++s) out.push_back(g_ring[s & (kRing - 1)].load(std::memory_order_relaxed));
    if (Serial() - from > kRing) {  // the render thread wrapped over the window while it was read
        out.resize(before);
        return false;
    }
    return true;
}

void NoteFrame() {
    if (!g_on.load(std::memory_order_acquire)) return;
    LARGE_INTEGER t{};
    ::QueryPerformanceCounter(&t);
    const uint64_t now = static_cast<uint64_t>(t.QuadPart);
    const uint64_t last = g_lastTicks.exchange(now, std::memory_order_relaxed);
    if (last == 0) return;
    const uint64_t n = g_n.load(std::memory_order_relaxed);
    g_ring[n & (kRing - 1)].store(static_cast<float>(TicksToMs(now - last)), std::memory_order_relaxed);
    g_n.store(n + 1, std::memory_order_release);
}

}  // namespace coop::dev::frame_gaps
