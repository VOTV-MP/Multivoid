// coop/world/bury/bury_use_wire.cpp -- see coop/world/bury/bury_use_wire.h.

#include "coop/world/bury/bury_use_wire.h"

#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/props/prop_record_wire.h"

#include <algorithm>
#include <chrono>
#include <utility>
#include <vector>

namespace coop::bury_use_wire {
namespace {

namespace prw = coop::props::prop_record_wire;
namespace bc  = coop::blob_chunks;

// A half-assembled tail is dropped after this long, swept once a second (the disc command's own TTL).
constexpr std::chrono::seconds kAssemblyTtl{kTailTtlMs / 1000};
constexpr std::chrono::seconds kSweepEvery{1};
// The most a blob completes to: a record's length and the record at its cap.
constexpr size_t kMaxBlobBytes = sizeof(uint16_t) + prw::kMaxRecordBytes;
// The chunks a client sends of its tails in one tick, and of one tail at the first send: the disc's carry sends a record whole, but a
// record up to 32 KiB is 150 chunks on the one ordered lane every other kind shares, so this lane's tails go a few at a time.
constexpr size_t kChunksPerTick = 4;

bc::Assembler g_asm;
std::chrono::steady_clock::time_point g_nextSweep{};

// A tail still being sent: the blob, and the chunk it goes on at.
struct Tail {
    uint32_t requestId;
    std::vector<uint8_t> blob;
    size_t next;
    size_t total;
};
std::vector<Tail> g_tails;

}  // namespace

bool Send(coop::net::Session* session, uint32_t requestId, const ue_wrap::save_record::SaveRecord& record) {
    Tail t{requestId, {}, 0, 0};
    if (!prw::AppRecord(t.blob, record)) return false;
    t.total = bc::ChunkCount(t.blob.size());
    const size_t n = std::min(kChunksPerTick, t.total);
    if (!bc::SendBlobSlice(session, coop::net::ReliableKind::BuryCarry, requestId, t.blob, 0, n)) return false;
    t.next = n;
    if (t.next < t.total) g_tails.push_back(std::move(t));
    return true;
}

void Pump(coop::net::Session* session, AbortFn onAbort) {
    size_t budget = kChunksPerTick;
    for (auto it = g_tails.begin(); it != g_tails.end() && budget > 0;) {
        const size_t n = std::min(budget, it->total - it->next);
        if (!session || !bc::SendBlobSlice(session, coop::net::ReliableKind::BuryCarry, it->requestId, it->blob, it->next, n)) {
            const uint32_t id = it->requestId;
            it = g_tails.erase(it);
            if (onAbort) onAbort(id);
            continue;
        }
        it->next += n;
        budget -= n;
        if (it->next >= it->total) it = g_tails.erase(it);
        else ++it;
    }
}

Feed OnChunk(const coop::net::BlobChunkPayload& chunk, uint8_t senderSlot, uint32_t& requestId, ue_wrap::save_record::SaveRecord& out,
             const char** why) {
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(chunk, senderSlot, blob)) return Feed::Incomplete;
    requestId = chunk.blobSeq;
    if (blob.size() > kMaxBlobBytes) {
        if (why) *why = "blob past the ceiling";
        return Feed::Malformed;
    }
    size_t o = 0;
    return prw::RdRecordToEnd(blob, o, out, why) ? Feed::Ok : Feed::Malformed;
}

void Sweep() {
    if (g_asm.Idle()) return;
    const auto now = std::chrono::steady_clock::now();
    if (now < g_nextSweep) return;
    g_nextSweep = now + kSweepEvery;
    g_asm.Sweep(now, kAssemblyTtl);
}

void OnPeerGone(uint8_t slot) { g_asm.ClearSlot(slot); }

void OnDisconnect() {
    g_asm.Clear();
    g_tails.clear();
}

}  // namespace coop::bury_use_wire
