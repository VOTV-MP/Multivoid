// coop/net/session_bulk.cpp -- the session's half of the bulk transfer (coop/net/bulk): it owns the worker, the
// receiver and the sender, feeds the receiver from the net thread's receive divert, hands the sender's messages to the
// transport through the paced send path, ends a client that breaks a rule, and tells both halves when a connection
// closes. The transfer itself, and every rule it judges, is in coop/net/bulk.

#include "coop/net/session.h"

#include "coop/net/bulk/bulk_receive.h"  // the receiver and its hooks
#include "coop/net/bulk/bulk_send.h"     // SetCurrentSender
#include "coop/net/net_clock.h"       // NowMs
#include "coop/net/peer_admission.h"  // ClientProvedHost
#include "session_bulk.h"             // co-located private header: the state this file builds
#include "session_lanes.h"            // co-located private header: the bulk kinds
#include "ue_wrap/core/log.h"

#include <utility>

namespace coop::net {

namespace {

ReliableKind KindOf(bulk::WireKind k) {
    switch (k) {
    case bulk::WireKind::Begin: return ReliableKind::BulkBegin;
    case bulk::WireKind::Chunk: return ReliableKind::BulkChunk;
    case bulk::WireKind::End:   return ReliableKind::BulkEnd;
    }
    return ReliableKind::BulkEnd;
}

}  // namespace

// Called before the net thread spawns, so the first message the receive divert routes finds the receiver built.
void Session::StartBulk_() {
    bulk_ = std::make_unique<BulkState>();
    BulkState* const b = bulk_.get();
    const bool host = cfg_.role == Role::Host;

    bulk::BulkReceiver::Hooks rx;
    rx.violation = [this](const bulk::Peer& p, bulk::Violation v, const char* what) {
        BulkViolation_(p.slot, p.connection, v == bulk::Violation::Flood, what);
    };
    // The host's receiver serves seated clients only (the divert drops the rest), and a client's world is judged by
    // its own announce.
    rx.worldReady = [this](const bulk::Peer& p) {
        return p.fromClient || (hooks_.ownWorldReady && hooks_.ownWorldReady());
    };
    rx.queueEnd = [b](const bulk::Peer& p, const bulk::BulkEndPayload& e) { b->sender.QueueEnd(p, e); };
    rx.inboundEnd = [b](const bulk::Peer& p, const bulk::BulkEndPayload& e) { b->sender.OnInboundEnd(p, e); };
    b->receiver.SetHooks(std::move(rx));

    bulk::BulkSender::Hooks tx;
    tx.peerOf = [this, host](int slot) {
        if (slot < 0 || slot >= kMaxPeers) return bulk::Peer{};
        return bulk::Peer{peerConns_[slot].load(), slot, host};
    };
    tx.worldReady = [this](const bulk::Peer& p) { return IsSlotWorldReady(p.slot); };
    // One message through the paced path: false is the transport's admission refusing it, and the pump retries the
    // same message next tick. A handle that is no longer the slot's is a closed connection, which TickBulk ends.
    tx.send = [this](const bulk::Peer& p, bulk::WireKind k, const void* payload, int len) {
        if (p.slot < 0 || p.slot >= kMaxPeers || peerConns_[p.slot].load() != p.connection) return false;
        return TrySendReliableToSlot(p.slot, KindOf(k), payload, len);
    };
    tx.readyPeers = [this, host](std::vector<bulk::Peer>& out) {
        for (int s = 0; s < kMaxPeers; ++s) {
            const uint32_t conn = peerConns_[s].load();
            if (conn != 0 && IsSlotWorldReady(s)) out.push_back(bulk::Peer{conn, s, host});
        }
    };
    tx.violation = [this](const bulk::Peer& p, bulk::Violation v, const char* what) {
        BulkViolation_(p.slot, p.connection, v == bulk::Violation::Flood, what);
    };
    b->sender.SetHooks(std::move(tx));

    b->worker.Start();
    bulk::SetCurrentSender(&b->sender);
}

// After the net thread has joined: the worker stops with its queue unrun, and every stream still open ends with its
// sink's Aborted, so each admitted Begin gets exactly one of Apply and Aborted.
void Session::StopBulk_() {
    if (!bulk_) return;
    bulk::SetCurrentSender(nullptr);
    bulk_->worker.Stop();
    bulk_->receiver.EndAll();
    bulk_->sender.EndAll();
    bulk_.reset();
}

// The net thread's route. A message on a handle the slot no longer holds is dropped before the table; a client takes
// nothing from the host before the host proved itself.
void Session::RouteBulk_(int peerSlot, uint32_t hConn, ReliableKind kind, const uint8_t* body, int len) {
    BulkState* const b = bulk_.get();
    if (!b || peerConns_[peerSlot].load() != hConn) return;
    if (cfg_.role == Role::Client && !peer_admission::ClientProvedHost()) {
        if (b->preProofSaid.exchange(hConn) != hConn)
            UE_LOGW("net: a bulk message before the host proved itself -- dropped; the rest of this connection's "
                    "are dropped unsaid");
        return;
    }
    const bulk::Peer peer{hConn, peerSlot, cfg_.role == Role::Host};
    const uint64_t now = NowMs();
    switch (kind) {
    case ReliableKind::BulkBegin: b->receiver.OnBegin(peer, body, len, now); break;
    case ReliableKind::BulkChunk: b->receiver.OnChunk(peer, body, len, now); break;
    case ReliableKind::BulkEnd:   b->receiver.OnEnd(peer, body, len, now); break;
    default: break;
    }
}

void Session::NoteBulkConnClosed_(uint32_t hConn) {
    BulkState* const b = bulk_.get();
    if (!b || hConn == 0) return;
    std::lock_guard<std::mutex> lk(b->closedMutex);
    b->closed.push_back(hConn);
}

// A client broke a rule an honest sender never breaks (bounds apply to clients only). The claim is by the handle the
// message arrived on, so a successor in the same slot is never ended for its predecessor.
void Session::BulkViolation_(int slot, uint32_t hConn, bool flood, const char* what) {
    if (slot < 1 || slot >= kMaxPeers) return;
    uint32_t claimed = hConn;
    // GEN: clear -- the claim only; KickClaimed clears the generation after the inbox erase, as Kick does.
    if (!peerConns_[slot].compare_exchange_strong(claimed, 0)) return;
    const EndReason code = flood ? EndReason::ReliableFlood : EndReason::MalformedTransfer;
    UE_LOGW("net: slot %d broke a bulk rule (%s) -- ending its link [%s]", slot, what, Describe(code).id);
    if (flood) RecordFlood(slot, hConn);
    KickClaimed(slot, hConn, code, flood ? "this machine sent more than a player can" : "malformed bulk transfer");
}

void Session::TickBulk() {
    BulkState* const b = bulk_.get();
    if (!b) return;
    std::vector<uint32_t> gone;
    {
        std::lock_guard<std::mutex> lk(b->closedMutex);
        gone.swap(b->closed);
    }
    for (const uint32_t h : gone) {
        b->receiver.OnDisconnect(h);
        b->sender.OnDisconnect(h);
    }
    b->receiver.Tick();
    b->sender.Tick(NowMs());
}

void Session::NoteBulkWorldChange() {
    BulkState* const b = bulk_.get();
    if (!b) return;
    b->receiver.NoteWorldChange();
    b->sender.NoteWorldChange();
}

}  // namespace coop::net
