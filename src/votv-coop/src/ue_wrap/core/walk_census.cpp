// ue_wrap/core/walk_census.cpp -- see walk_census.h.
#include "ue_wrap/core/walk_census.h"

#include <atomic>
#include <cstdint>
#include <iterator>

namespace ue_wrap::walk_census {
namespace {

std::atomic<unsigned long long> g_walks{0};
std::atomic<unsigned long long> g_unattributed{0};

// Open-addressed by site: a slot's site is claimed once and never changes.
struct Site {
    std::atomic<void*> ip{nullptr};
    std::atomic<unsigned long long> count{0};
};
constexpr int kSites = kSiteSlots;
Site g_sites[kSites];

// One thread's walks since its BeginFrame, by site. Threads do not share it, so it needs no lock.
struct Ledger {
    struct Row { void* site; int walks; long long us; };
    Row       rows[16] = {};
    int       used = 0;
    int       walks = 0;
    long long us = 0;
};
thread_local Ledger t_frame;

void Count(void* callSite) {
    g_walks.fetch_add(1, std::memory_order_relaxed);
    const size_t h = (reinterpret_cast<uintptr_t>(callSite) >> 4) % kSites;
    for (int k = 0; k < kSites; ++k) {
        Site& s = g_sites[(h + k) % kSites];
        void* cur = s.ip.load(std::memory_order_acquire);
        if (!cur && s.ip.compare_exchange_strong(cur, callSite, std::memory_order_acq_rel)) cur = callSite;
        if (cur == callSite) {
            s.count.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
    g_unattributed.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace

ArrayWalk::ArrayWalk(void* callSite) : site_(callSite), t0_(std::chrono::steady_clock::now()) { Count(callSite); }

ArrayWalk::~ArrayWalk() {
    const long long us =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0_).count();
    Ledger& f = t_frame;
    ++f.walks;
    f.us += us;
    int i = 0;
    while (i < f.used && f.rows[i].site != site_) ++i;
    if (i == f.used) {
        if (f.used == static_cast<int>(std::size(f.rows))) return;
        f.rows[f.used++] = {site_, 0, 0};
    }
    ++f.rows[i].walks;
    f.rows[i].us += us;
}

void BeginFrame() { t_frame = {}; }

FrameWalks ThisFramesWalks() {
    const Ledger& f = t_frame;
    FrameWalks out{f.walks, f.us};
    for (int i = 0; i < f.used; ++i)
        if (!out.topSite || f.rows[i].us > out.topUs) {
            out.topSite = f.rows[i].site;
            out.topWalks = f.rows[i].walks;
            out.topUs = f.rows[i].us;
        }
    return out;
}

unsigned long long ArrayWalkCountTotal() { return g_walks.load(std::memory_order_relaxed); }

unsigned long long ArrayWalkUnattributedTotal() { return g_unattributed.load(std::memory_order_relaxed); }

bool ArrayWalkSiteAt(int i, void** outSite, unsigned long long* outCount) {
    if (i < 0 || i >= kSites) return false;
    *outSite = g_sites[i].ip.load(std::memory_order_acquire);
    *outCount = g_sites[i].count.load(std::memory_order_relaxed);
    return true;
}

}  // namespace ue_wrap::walk_census
