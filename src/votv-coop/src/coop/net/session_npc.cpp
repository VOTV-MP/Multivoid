// coop/net/session_npc.cpp -- NPC pose-batch send/receive for Session.
//
// Owns the unreliable HOST->client NPC pose batch (MsgType::EntityPose): the host serializes
// its live batch ONCE per send (SerializeLocalNpcBatch) before the per-peer fan-out, and
// clients parse and newest-wins-store each datagram (StoreRemoteNpcBatch) for the game thread
// to take (TakeRemoteNpcBatch). The per-peer PacketHeader stamp and SendMessageToConnection
// stay in the send round (session_streams.cpp, SendStreamsTick), which owns the per-peer conn
// handle and a fresh seq. Mutex discipline: the local batch under localMutex_, the received one
// (host_.npcBatch) under remoteMutex_.

#include "coop/net/session.h"

#include "coop/net/npc_pose_bytes.h"
#include "coop/net/protocol.h"  // PacketHeader / EntityPose{Snapshot,BatchHeader} / kMaxNpcBatchEntries

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace coop::net {
namespace {
std::atomic<uint64_t> g_bytesBuilt{0}, g_bytesTaken{0};  // [dev] npc_pose_bytes
}  // namespace

namespace npc_pose_bytes {
uint64_t Built() { return g_bytesBuilt.load(std::memory_order_relaxed); }
uint64_t Taken() { return g_bytesTaken.load(std::memory_order_relaxed); }
}  // namespace npc_pose_bytes

void Session::SetLocalNpcPoseBatch(const std::vector<EntityPoseSnapshot>& batch) {
    std::lock_guard<std::mutex> lk(localMutex_);
    outbound_.npcBatch = batch;  // empty -> nothing to fan out (NPCs gone); the copy reuses the capacity
}

bool Session::TakeRemoteNpcBatch(std::vector<EntityPoseSnapshot>& out) {
    return TakeHost(&HostStreams::npcBatch, out);  // consume-once
}

int Session::SerializeLocalNpcBatch(uint8_t* buf) {
    // Serialize ONCE per send (same body for every peer; only the per-peer header seq differs). One
    // datagram = PacketHeader(20) + EntityPoseBatchHeader(4) + N*EntityPoseSnapshot(44 B each),
    // MTU-capped at kMaxNpcBatchEntries. The leading PacketHeader bytes are left for the caller to
    // stamp per-peer.
    std::lock_guard<std::mutex> lk(localMutex_);
    if (outbound_.npcBatch.empty()) return 0;
    size_t n = outbound_.npcBatch.size();
    if (n > static_cast<size_t>(kMaxNpcBatchEntries)) n = kMaxNpcBatchEntries;  // cap (TickPoseStream already caps)
    EntityPoseBatchHeader bh{};
    bh.count = static_cast<uint8_t>(n);
    std::memcpy(buf + sizeof(PacketHeader), &bh, sizeof(bh));
    std::memcpy(buf + sizeof(PacketHeader) + sizeof(bh), outbound_.npcBatch.data(),
                n * sizeof(EntityPoseSnapshot));
    const int bytes = static_cast<int>(sizeof(PacketHeader) + sizeof(bh) + n * sizeof(EntityPoseSnapshot));
    g_bytesBuilt.fetch_add(static_cast<uint64_t>(bytes), std::memory_order_relaxed);
    return bytes;
}

void Session::StoreRemoteNpcBatch(const void* data, int len, uint32_t seq) {
    // HOST->client NPC pose batch. The host ORIGINATES it (never relays or receives it), so this
    // lands only on clients. Parse and store the LATEST into the npc-batch slot the game thread
    // takes (npc_mirror::TickClientNpcs); newest-wins via seq, written in place into the buffer the
    // last take handed back. Per-entry float validation happens at the game-thread apply, so a NaN
    // cannot reach SetActorLocation. A host refuses one from a client, the trash lane's role gate.
    if (role() == Role::Host) {
        RefuseClientBatch(HostBatch::Npc, "npc", "EntityPose");
        return;
    }
    if (len < static_cast<int>(sizeof(PacketHeader) + sizeof(EntityPoseBatchHeader))) return;
    EntityPoseBatchHeader bh;
    std::memcpy(&bh, static_cast<const uint8_t*>(data) + sizeof(PacketHeader), sizeof(bh));
    const int count = bh.count;
    if (count > kMaxNpcBatchEntries) return;  // malformed
    const int need = static_cast<int>(sizeof(PacketHeader) + sizeof(EntityPoseBatchHeader)) +
                     count * static_cast<int>(sizeof(EntityPoseSnapshot));
    if (len < need) return;  // truncated datagram
    g_bytesTaken.fetch_add(static_cast<uint64_t>(need), std::memory_order_relaxed);
    std::lock_guard<std::mutex> lk(remoteMutex_);
    std::vector<EntityPoseSnapshot>* batch = host_.npcBatch.Claim(seq);
    if (!batch) return;  // stale, or a duplicate
    batch->resize(static_cast<size_t>(count));
    if (count > 0)
        std::memcpy(batch->data(),
                    static_cast<const uint8_t*>(data) + sizeof(PacketHeader) + sizeof(EntityPoseBatchHeader),
                    static_cast<size_t>(count) * sizeof(EntityPoseSnapshot));
}

}  // namespace coop::net
