// coop/content_budget/content_budget.cpp -- see coop/content_budget/content_budget.h.
//
// The floor is 256 KiB/s idle, the same proportion of it while a Save streams (a flat floor would hand the content a whole
// thin link). One item and one source slot each take at most a quarter of what is left: what is charged to them keeps them
// busy for the time it takes at that quarter, so an item's fan-out interval scales with its bytes times the peers it goes
// to. Delivery, not a paced rate, because delivery cannot exceed the uplink and stays honest under any send-rate law
// (Session::LinkGoodputSumBps).
//
// Divergence from MTA, which rates each connection on its own (CLatentSendQueue.cpp:66-75): ours shares the host's uplink,
// the real bottleneck, measured as one GNS token bucket per process.
#include "coop/content_budget/content_budget.h"

#include "coop/player/slot_count.h"  // kMaxPeers
#include "coop/net/session.h"
#include "coop/save/save_transfer.h"  // SaveStreaming

#include <algorithm>
#include <atomic>
#include <deque>
#include <unordered_map>

namespace coop::content_budget {
namespace {

// The idle floor: the thinnest link the transport is measured on (the network matrix's 256 KiB/s rows).
constexpr int64_t kFloorBps = 256 * 1024;
constexpr uint64_t kWindowMs = 2000;
// The least gap between two fan-outs of one item, whatever the budget.
constexpr uint64_t kMinIntervalMs = 2000;

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<bool>                g_off{false};

struct Charge {
    uint64_t atMs = 0;
    size_t   bytes = 0;
};
std::deque<Charge> g_window;      // the bytes charged in the last kWindowMs
size_t             g_windowBytes = 0;
std::unordered_map<ItemKey, uint64_t, ItemKeyHash> g_itemBusy;  // until when an item's share is spoken for
uint64_t           g_slotBusy[coop::players::kMaxPeers] = {};   // the same for a source slot (the host is slot 0)

void Trim(uint64_t nowMs) {
    while (!g_window.empty() && nowMs - g_window.front().atMs > kWindowMs) {
        g_windowBytes -= g_window.front().bytes;
        g_window.pop_front();
    }
}

// The content's share of the links' delivery right now: the fraction of CapBps, by whether a joiner's Save is in flight.
int64_t ShareCap() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s ? CapBps(s->LinkGoodputSumBps(), coop::save_transfer::SaveStreaming()) : 0;
}

size_t SlotIndex(int src) { return src >= 0 && src < coop::players::kMaxPeers ? static_cast<size_t>(src) : 0; }

}  // namespace

int64_t CapBps(int64_t goodputSumBps, bool saveStreaming) {
    return goodputSumBps / (saveStreaming ? kSaveStreamingDivisor : kIdleDivisor);
}

// The floor lets a quiet session start. While a joiner's Save streams it keeps the same promise as the cap: one sixth
// of the thinnest link the transport is measured on (256 KiB/s / 6 = 43 KiB/s), so even at the floor the Save keeps
// five sixths of that link (1.2x at most). A floor above that sixth would break the promise on exactly that link.
int64_t FloorBps(bool saveStreaming) {
    return saveStreaming ? kFloorBps / kSaveStreamingDivisor : kFloorBps;
}

void SetSession(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void SetOff(bool off) { g_off.store(off, std::memory_order_release); }

int64_t Bps(uint64_t nowMs) {
    Trim(nowMs);
    const int64_t own = static_cast<int64_t>(g_windowBytes) * 1000 / static_cast<int64_t>(kWindowMs);
    return std::max(FloorBps(coop::save_transfer::SaveStreaming()), ShareCap() - own);
}

bool Allows(uint64_t nowMs, ItemKey item, int src, size_t bytes) {
    if (g_off.load(std::memory_order_acquire)) return true;
    Trim(nowMs);
    const auto busy = g_itemBusy.find(item);
    if (busy != g_itemBusy.end() && nowMs < busy->second) return false;
    if (nowMs < g_slotBusy[SlotIndex(src)]) return false;
    // The window: its own bytes plus these within the cap over the window. A window with no charged bytes in it always
    // lets one send start, however large: the floor is a rate, not a size.
    if (g_windowBytes == 0) return true;
    const int64_t cap = std::max(FloorBps(coop::save_transfer::SaveStreaming()), ShareCap());
    return static_cast<int64_t>(g_windowBytes + bytes) * 1000 <= cap * static_cast<int64_t>(kWindowMs);
}

void Spend(uint64_t nowMs, ItemKey item, int src, size_t bytes, bool markItem) {
    if (g_off.load(std::memory_order_acquire)) return;
    const int64_t quarter = std::max<int64_t>(1, Bps(nowMs) / 4);
    const uint64_t holdMs = static_cast<uint64_t>(bytes) * 1000 / static_cast<uint64_t>(quarter);
    if (markItem) {
        uint64_t& busy = g_itemBusy[item];
        busy = std::max(busy, nowMs) + holdMs;
    }
    uint64_t& slot = g_slotBusy[SlotIndex(src)];
    slot = std::max(slot, nowMs) + holdMs;
    g_window.push_back(Charge{nowMs, bytes});
    g_windowBytes += bytes;
}

uint64_t FanoutIntervalMs(uint64_t nowMs, size_t bytes, int peers) {
    if (g_off.load(std::memory_order_acquire)) return kMinIntervalMs;
    const int64_t quarter = std::max<int64_t>(1, Bps(nowMs) / 4);
    const uint64_t scaled = static_cast<uint64_t>(bytes) * static_cast<uint64_t>(std::max(1, peers)) * 1000 /
                            static_cast<uint64_t>(quarter);
    return std::max(kMinIntervalMs, scaled);
}

void Clear() {
    g_window.clear();
    g_windowBytes = 0;
    g_itemBusy.clear();
    for (uint64_t& s : g_slotBusy) s = 0;
}

void SelfTest(const std::function<void(bool, const char*)>& check) {
    constexpr int64_t kLink = 6 * 1024 * 1024;
    check(CapBps(kLink, false) == kLink / 2, "the lane's cap is half the delivery while no Save streams");
    check(CapBps(kLink, true) == kLink / 6, "the lane's cap is a sixth of the delivery while a joiner's Save streams");
    check(FloorBps(false) == 256 * 1024 && FloorBps(true) == 256 * 1024 / 6,
          "the floor is the thin link while idle and a sixth of it while a Save streams (the 1.2x promise holds at the floor)");
    check(CapBps(0, true) == 0 && CapBps(0, false) == 0, "no measured delivery is no cap, either way");
    // The joiner's promise: a Save that keeps the rest of the link takes at most 1.2 times as long (link / rest <= 1.2).
    const int64_t kept = kLink - CapBps(kLink, true);
    check(kLink * 10 <= kept * 12, "a sixth leaves the Save at most 20% slower");
    const int64_t keptHalf = kLink - CapBps(kLink, false);
    check(kLink * 10 > keptHalf * 12, "the idle half alone would break the 20% rule: the fraction narrows for the Save");
}

}  // namespace coop::content_budget
