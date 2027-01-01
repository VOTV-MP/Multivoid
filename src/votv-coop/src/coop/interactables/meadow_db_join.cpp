// coop/interactables/meadow_db_join.cpp -- the meadow lane's side of the join seed (see
// coop/interactables/meadow_db_sync.h and coop/session/join_seed.h): the database as the list, the waiting
// lines it masks, the rows and the pen's lines it sends, and the canonical order behind them. The lane's
// state and its sends come through meadow_db_internal.h.

#include "coop/interactables/meadow_db_sync.h"

#include "coop/interactables/meadow_db_hash.h"
#include "coop/interactables/meadow_db_internal.h"
#include "coop/interactables/signal_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/row_pen/row_pen.h"
#include "coop/session/join_seed.h"

#include "ue_wrap/desk/meadow_store.h"
#include "ue_wrap/desk/signal_dynamic.h"

#include <map>
#include <vector>

namespace coop::meadow_db_sync {
namespace {

namespace I  = internal;
namespace MH = coop::meadow_db_hash;
namespace MS = ue_wrap::meadow_store;
namespace SD = ue_wrap::signal_dynamic;

// The database's order as the list was last read, for the order line: a seed reads the list and sends the
// order in one call.
std::vector<uint64_t> g_seq;

bool SeedHashArray(std::map<uint64_t, int32_t>& out) {
    return MS::EnsureResolved() && MH::HashStore(out, &g_seq);
}

// The mask criterion: a pending born before the snapshot has its effect inside the save the joiner loaded,
// so the retry must skip this slot; younger pendings deliver through the retry and stay out of the seed.
void SeedMask(int peerSlot, uint64_t opAtCut, std::map<uint64_t, int32_t>& delta) {
    for (auto& p : I::Waiting()) {
        if (p.bornOp <= opAtCut) p.excludeMask.Set(peerSlot);
        else delta[p.hash] -= p.isDelete ? -1 : 1;
    }
}

int SeedSendAppendToSlot(coop::net::Session* s, int peerSlot, uint64_t hash, int32_t count) {
    const int32_t idx = MH::IndexOf(hash);
    if (idx < 0) return 0;  // raced away; the store moved -- fine
    SD::Row r;
    if (!MS::ReadRow(idx, r)) return 0;
    const std::vector<uint8_t> blob = coop::signal_wire::Serialize(r);
    int sent = 0;
    for (int32_t k = 0; k < count; ++k) {
        if (coop::blob_chunks::SendBlobToSlot(s, peerSlot, coop::net::ReliableKind::MeadowAppend, I::NextSeq(),
                                              blob))
            ++sent;
    }
    return sent;
}

int SeedSendDeleteToSlot(coop::net::Session* s, int peerSlot, uint64_t hash, int32_t count) {
    coop::net::ContentHashPayload cp{hash};
    int sent = 0;
    for (int32_t k = 0; k < count; ++k) {
        if (s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::MeadowDelete, &cp, sizeof(cp))) ++sent;
    }
    return sent;
}

// The session never relays an order line, so none is forwarded.
int SeedForwardLine(coop::net::Session* s, int peerSlot, row_pen::Kind kind, const std::vector<uint8_t>& blob,
                    uint64_t hash, const row_pen::Author& /*author*/) {
    if (kind == row_pen::Kind::Append)
        return coop::blob_chunks::SendBlobToSlot(s, peerSlot, coop::net::ReliableKind::MeadowAppend, I::NextSeq(),
                                                 blob) ? 1 : 0;
    if (kind == row_pen::Kind::Delete) {
        coop::net::ContentHashPayload cp{hash};
        return s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::MeadowDelete, &cp, sizeof(cp)) ? 1 : 0;
    }
    return 0;
}

// The canonical order always rides after the rows on the same FIFO lane: the joiner's save order may
// predate in-window moves, the seed's appends went in hash order, and order is synced state. The FIFO
// guard: with lines still waiting, or parked in the pen behind the host's own database, the order would
// name a sequence the joiner does not hold, so it is owed to this slot and the retry sends it once none
// waits -- as it is when this send is refused.
const char* SeedOrder(coop::net::Session* s, int peerSlot, const coop::join_seed::Sent& sent) {
    int sentO = 0;
    if (!g_seq.empty()) {
        if (I::Waiting().empty() && I::Pen().Parked() == 0 && I::SendOrder(s, g_seq, peerSlot)) sentO = 1;
        else I::OweOrderTo(peerSlot);
    }
    I::CountSeedLines(static_cast<uint64_t>(sent.appends + sent.deletes + sent.fwdAppends + sent.fwdDeletes +
                                            sentO));
    return sentO ? " +order" : "";
}

constexpr coop::join_seed::LaneAdapter kSeedAdapter{
    "meadow_db", &SeedHashArray, &SeedMask, /*Untold=*/nullptr, &SeedSendAppendToSlot,
    &SeedSendDeleteToSlot, &I::Pen, &SeedForwardLine, &I::OpCounter, &SeedOrder};
coop::join_seed::Seeder g_seeder{kSeedAdapter};

}  // namespace

void CaptureJoinSnapshot(int peerSlot) {
    if (!I::IsHost()) return;
    g_seeder.Capture(peerSlot);
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    if (!I::IsHost()) return;
    g_seeder.SeedForSlot(I::SessionPtr(), peerSlot, !I::DatabaseAway());
}

bool SeedOwedToAny() { return g_seeder.HasOwed(); }

void CancelJoinSnapshot(int peerSlot) {
    if (peerSlot <= 0 || peerSlot >= coop::net::kMaxPeers) return;
    g_seeder.Cancel(peerSlot);
    I::ForgetSlot(static_cast<uint8_t>(peerSlot));
    for (auto& p : I::Waiting()) {
        p.excludeMask.Clear(peerSlot);   // slot reuse must not inherit stale excludes
        p.sentMask.Clear(peerSlot);
    }
}

namespace internal {

coop::join_seed::Seeder& JoinSeeder() { return g_seeder; }

}  // namespace internal

}  // namespace coop::meadow_db_sync
