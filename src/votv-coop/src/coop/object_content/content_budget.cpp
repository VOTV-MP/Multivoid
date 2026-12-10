// coop/object_content/content_budget.cpp -- the lane's egress bound on the host (see content_detail.h).
//
// The whole lane may send at most a FRACTION of what the host's links measurably deliver together, less the lane's own
// bytes of the last two seconds (so the bound does not feed on itself), floored so a quiet session can start: 256 KiB/s
// idle, the same proportion of it while a Save streams (a flat floor would hand the lane a whole thin link). The fraction
// is HALF, except while any joiner's Save streams to any slot: then ONE SIXTH. That is the joiner's promise (principle
// 8): a Save that keeps a fraction (1 - f) of the link takes 1 / (1 - f) as long, so with f = 1/6 it takes 1 / (5/6) =
// 1.2 times as long at most, the "20% slower" the content drill judges. One board and one source slot each take at most a
// quarter of what is left: a picture charged to them keeps them busy for the time it takes at that quarter, so a board's
// fan-out interval scales with its bytes times the peers it goes to. Delivery, not a paced rate, because delivery cannot
// exceed the uplink and stays honest under any send-rate law (SendRateControl::GoodputSumBps). Game thread.
//
// Divergence from MTA, which rates each connection on its own (CLatentSendQueue.cpp:66-75): ours shares the host's uplink, the
// real bottleneck, measured as one GNS token bucket per process.
#include "coop/object_content/content_detail.h"

#include "coop/object_content/content_dev.h"   // Red().budgetOff

#include "coop/player/slot_count.h"  // kMaxPeers
#include "coop/net/session.h"
#include "coop/save/save_transfer.h"  // SaveStreaming

#include <algorithm>
#include <deque>
#include <unordered_map>

namespace coop::object_content::detail::budget {
namespace {

// The idle floor: the thinnest link the transport is measured on (the network matrix's 256 KiB/s rows).
constexpr int64_t kFloorBps = 256 * 1024;
constexpr uint64_t kWindowMs = 2000;
// The least gap between two fan-outs of one board, whatever the budget.
constexpr uint64_t kMinIntervalMs = 2000;

struct Charge {
    uint64_t atMs = 0;
    size_t   bytes = 0;
};
std::deque<Charge> g_window;      // the lane's bytes of the last kWindowMs
size_t             g_windowBytes = 0;
std::unordered_map<BoardKey, uint64_t, BoardKeyHash> g_boardBusy;  // until when a board's share is spoken for
uint64_t           g_slotBusy[coop::players::kMaxPeers] = {};          // the same for a source slot (the host is slot 0)

void Trim(uint64_t nowMs) {
    while (!g_window.empty() && nowMs - g_window.front().atMs > kWindowMs) {
        g_windowBytes -= g_window.front().bytes;
        g_window.pop_front();
    }
}

// The lane's share of the links' delivery right now: the fraction of CapBps, by whether a joiner's Save is in flight.
int64_t LaneCap() {
    coop::net::Session* const s = Sess();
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

int64_t Bps(uint64_t nowMs) {
    Trim(nowMs);
    const int64_t own = static_cast<int64_t>(g_windowBytes) * 1000 / static_cast<int64_t>(kWindowMs);
    return std::max(FloorBps(coop::save_transfer::SaveStreaming()), LaneCap() - own);
}

bool Allows(uint64_t nowMs, BoardKey b, int src, size_t bytes) {
    if (dev::Red().budgetOff) return true;   // the content drill's red: the lane runs unbudgeted
    Trim(nowMs);
    const auto busy = g_boardBusy.find(b);
    if (busy != g_boardBusy.end() && nowMs < busy->second) return false;
    if (nowMs < g_slotBusy[SlotIndex(src)]) return false;
    // The lane's window: its own bytes plus this picture within the lane's cap over the window. A window with none of
    // the lane's bytes in it always lets one picture start, however large: the floor is a rate, not a size.
    if (g_windowBytes == 0) return true;
    const int64_t cap = std::max(FloorBps(coop::save_transfer::SaveStreaming()), LaneCap());
    return static_cast<int64_t>(g_windowBytes + bytes) * 1000 <= cap * static_cast<int64_t>(kWindowMs);
}

void Spend(uint64_t nowMs, BoardKey b, int src, size_t bytes, bool markBoard) {
    if (dev::Red().budgetOff) return;
    const int64_t quarter = std::max<int64_t>(1, Bps(nowMs) / 4);
    const uint64_t holdMs = static_cast<uint64_t>(bytes) * 1000 / static_cast<uint64_t>(quarter);
    if (markBoard) {
        uint64_t& board = g_boardBusy[b];
        board = std::max(board, nowMs) + holdMs;
    }
    uint64_t& slot = g_slotBusy[SlotIndex(src)];
    slot = std::max(slot, nowMs) + holdMs;
    g_window.push_back(Charge{nowMs, bytes});
    g_windowBytes += bytes;
}

uint64_t FanoutIntervalMs(uint64_t nowMs, size_t bytes, int peers) {
    if (dev::Red().budgetOff) return kMinIntervalMs;
    const int64_t quarter = std::max<int64_t>(1, Bps(nowMs) / 4);
    const uint64_t scaled = static_cast<uint64_t>(bytes) * static_cast<uint64_t>(std::max(1, peers)) * 1000 /
                            static_cast<uint64_t>(quarter);
    return std::max(kMinIntervalMs, scaled);
}

void Clear() {
    g_window.clear();
    g_windowBytes = 0;
    g_boardBusy.clear();
    for (uint64_t& s : g_slotBusy) s = 0;
}

}  // namespace coop::object_content::detail::budget
