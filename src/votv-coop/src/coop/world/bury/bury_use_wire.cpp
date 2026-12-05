// coop/world/bury/bury_use_wire.cpp -- see coop/world/bury/bury_use_wire.h.

#include "coop/world/bury/bury_use_wire.h"

#include "coop/net/blob_chunks.h"
#include "coop/props/prop_record_wire.h"

#include <chrono>
#include <vector>

namespace coop::bury_use_wire {
namespace {

namespace prw = coop::props::prop_record_wire;

// A half-assembled tail is dropped after this long, swept once a second (the disc command's own TTL).
constexpr std::chrono::seconds kAssemblyTtl{10};
constexpr std::chrono::seconds kSweepEvery{1};
// The most a blob completes to: a record's length and the record at its cap.
constexpr size_t kMaxBlobBytes = sizeof(uint16_t) + prw::kMaxRecordBytes;

coop::blob_chunks::Assembler g_asm;
std::chrono::steady_clock::time_point g_nextSweep{};

}  // namespace

bool Send(coop::net::Session* session, uint32_t requestId, const ue_wrap::save_record::SaveRecord& record) {
    std::vector<uint8_t> blob;
    if (!prw::AppRecord(blob, record)) return false;
    return coop::blob_chunks::SendBlob(session, coop::net::ReliableKind::BuryCarry, requestId, blob);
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

void OnDisconnect() { g_asm.Clear(); }

}  // namespace coop::bury_use_wire
