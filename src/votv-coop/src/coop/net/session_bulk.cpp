// coop/net/session_bulk.cpp -- the session's half of the bulk transfer (coop/net/bulk): it owns the worker, the
// receiver and the sender, feeds the receiver from the net thread's receive divert, hands the sender's messages to the
// transport through the paced send path, ends a client that breaks a rule, and tells both halves when a connection
// closes. The transfer itself, and every rule it judges, is in coop/net/bulk.

#include "coop/net/session.h"

#include "coop/net/bulk/bulk_receive.h"  // the receiver and its hooks
#include "coop/config/config.h"           // ResolveInt
#include "coop/config/config_registry.h"  // rows::stall_world_stream_at_pct
#include "coop/net/bulk/bulk_send.h"     // SetCurrentSender
#include "coop/net/fake_link_steps.h"  // NoteOrigin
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

void Session::TickBulk() { bulk_->Tick(); }
void Session::NoteBulkWorldChange() { bulk_->WorldChange(); }

std::shared_ptr<BulkState> Session::BulkHub::Live() {
    std::lock_guard<std::mutex> lk(mu_);
    return live_;
}

// Called before the net thread spawns, so the first message the receive divert routes finds the receiver built.
void Session::BulkHub::Start(Session& s) {
    auto state = std::make_shared<BulkState>();
    BulkState* const b = state.get();
    Session* const self = &s;
    const bool host = s.cfg_.role == Role::Host;

    bulk::BulkReceiver::Hooks rx;
    rx.violation = [this, self](const bulk::Peer& p, bulk::Violation v, const char* what) {
        Violation(*self, p.slot, p.connection, v == bulk::Violation::Flood, what);
    };
    // The host's receiver serves seated clients only (the divert drops the rest). A client's world is judged by the
    // announce settled: false from a world change until the re-announce, so a Begin in between is refused pre-world.
    rx.worldReady = [self](const bulk::Peer& p) {
        return p.fromClient || (self->hooks_.ownWorldReady && self->hooks_.ownWorldReady());
    };
    rx.queueEnd = [b](const bulk::Peer& p, const bulk::BulkEndPayload& e) { return b->sender.QueueEnd(p, e); };
    rx.inboundEnd = [b](const bulk::Peer& p, const bulk::BulkEndPayload& e) { b->sender.OnInboundEnd(p, e); };
    b->receiver.SetHooks(std::move(rx));

    bulk::BulkSender::Hooks tx;
    tx.peerOf = [self, host](int slot) {
        if (slot < 0 || slot >= kMaxPeers) return bulk::Peer{};
        return bulk::Peer{self->peerConns_[slot].load(), slot, host};
    };
    tx.worldReady = [self](const bulk::Peer& p) { return self->IsSlotWorldReady(p.slot); };
    // One message through the paced path: false is the transport's admission refusing it, and the pump retries the
    // same message next tick. A handle that is no longer the slot's is a closed connection, which Tick ends.
    tx.send = [self](const bulk::Peer& p, bulk::WireKind k, const void* payload, int len) {
        if (p.slot < 0 || p.slot >= kMaxPeers || self->peerConns_[p.slot].load() != p.connection) return false;
        return self->TrySendReliableToSlot(p.slot, KindOf(k), payload, len);
    };
    // The admission test TrySendReliableToSlot makes (one function, AdmitsPaced_), asked before a chunk is copied; a
    // refusal is counted there and TrySend is not reached, so it is counted once.
    tx.admits = [self](const bulk::Peer& p, size_t bytes) {
        if (p.slot < 0 || p.slot >= kMaxPeers || self->peerConns_[p.slot].load() != p.connection) return false;
        return self->AdmitsPaced_(p.slot, static_cast<int>(sizeof(PacketHeader) + sizeof(ReliableHeader) + bytes));
    };
    // The Save's fake-link origin (net.fakelink_steps `begin`): the instant the transport took the Begin.
    tx.beginSent = [](const bulk::Peer&, bulk::TypeId type, uint32_t) {
        if (type == bulk::kTypeSave) fake_link_steps::NoteOrigin(fake_link_steps::Origin::Begin);
    };
    tx.readyPeers = [self, host](std::vector<bulk::Peer>& out) {
        for (int slot = 0; slot < kMaxPeers; ++slot) {
            const uint32_t conn = self->peerConns_[slot].load();
            if (conn != 0 && self->IsSlotWorldReady(slot)) out.push_back(bulk::Peer{conn, slot, host});
        }
    };
    // What the peer's link delivers, for the Save's share of the other connections (bulk_share.h).
    tx.goodputBps = [self](const bulk::Peer& p) { return self->LinkGoodputBps(p.slot); };
    tx.violation = [this, self](const bulk::Peer& p, bulk::Violation v, const char* what) {
        Violation(*self, p.slot, p.connection, v == bulk::Violation::Flood, what);
    };
    b->sender.SetHooks(std::move(tx));

    // The bulk drill's rows, read only while `bulk_drill` is set: the Dev types' budget, the stale-chunk lines, the
    // sender's dev options and misbehaviour, and the red arms (bulk_dev.h). The Save's stall row alone also turns the
    // dev options on, for its own hold.
    const bool drill = coop::config::ResolveEnum(coop::config_registry::rows::bulk_drill) == "1";
    bulk::DevReds reds;
    if (drill) {
        reds.boundOff = coop::config::ResolveFlag(coop::config_registry::rows::bulk_bound_off);
        reds.crcSkip = coop::config::ResolveFlag(coop::config_registry::rows::bulk_crc_skip);
        reds.priorityOff = coop::config::ResolveFlag(coop::config_registry::rows::bulk_priority_off);
        reds.disconnectKeep = coop::config::ResolveFlag(coop::config_registry::rows::bulk_disconnect_keep);
        reds.hostMalformedLeave = coop::config::ResolveFlag(coop::config_registry::rows::bulk_host_malformed_leave);
        reds.malformedTolerate = coop::config::ResolveFlag(coop::config_registry::rows::bulk_malformed_tolerate);
    }
    b->receiver.SetReds(reds);
    b->sender.SetReds(reds);
    b->receiver.SetDevBudget(drill);
    b->receiver.SetLogStale(drill);
    b->sender.SetMisbehave(drill && coop::config::ResolveFlag(coop::config_registry::rows::bulk_drill_misbehave));
    b->sender.SetDevOptions(drill || coop::config::ResolveInt(coop::config_registry::rows::stall_world_stream_at_pct) > 0);

    // A worker that did not start has said so (its one error line) and reads Failed(): the receiver refuses every Begin
    // busy and the sender every Send, so no stream is left waiting on a thread that is not there.
    b->worker.Start();
    bulk::SetCurrentSender(&b->sender);
    bulk::SetCurrentReceiver(&b->receiver);
    {
        std::lock_guard<std::mutex> lk(mu_);
        live_ = std::move(state);
    }
    liveFlag_.store(true, std::memory_order_release);
}

// Any thread, after the net thread has joined: the worker stops (the running job finishes, queued jobs do not run) and
// the state is parked. Every stream still open is ended by the game thread's next Tick, each admitted Begin getting
// exactly one of Apply and Aborted there: the sinks and the sender are game-thread-only.
void Session::BulkHub::Stop() {
    std::shared_ptr<BulkState> state;
    {
        std::lock_guard<std::mutex> lk(mu_);
        state = std::move(live_);
        liveFlag_.store(false, std::memory_order_release);
    }
    if (!state) return;
    bulk::SetCurrentSender(nullptr);
    bulk::SetCurrentReceiver(nullptr);
    state->worker.Stop();
    {
        std::lock_guard<std::mutex> lk(mu_);
        ending_.push_back(std::move(state));
    }
    endingOwed_.store(true, std::memory_order_release);
}

// The game thread: every parked state's streams end here, and the state dies when the last reference goes.
void Session::BulkHub::DrainEnding() {
    std::vector<std::shared_ptr<BulkState>> take;
    {
        std::lock_guard<std::mutex> lk(mu_);
        take.swap(ending_);
        endingOwed_.store(false, std::memory_order_release);
    }
    for (std::shared_ptr<BulkState>& state : take) {
        state->receiver.EndAll();
        state->sender.EndAll();
    }
}

// The session object is going away with no game thread left to answer a sink: what is still parked is dropped, with
// one line counting the streams that never got their Aborted.
void Session::BulkHub::DropAtExit() {
    std::vector<std::shared_ptr<BulkState>> take;
    {
        std::lock_guard<std::mutex> lk(mu_);
        take.swap(ending_);
    }
    size_t streams = 0;
    for (const std::shared_ptr<BulkState>& state : take) {
        const bulk::BulkReceiver::Counts n = state->receiver.Count();
        streams += static_cast<size_t>(n.receiving + n.validating + n.ending) + state->sender.LiveStreams();
    }
    if (streams > 0)
        UE_LOGI("bulk: the process ended with %zu stream(s) still open -- their sinks' Aborted calls are dropped", streams);
}

// The net thread's route. A message on a handle the slot no longer holds is dropped before the table; a client takes
// nothing from the host before the host proved itself.
void Session::BulkHub::Route(Session& s, int peerSlot, uint32_t hConn, ReliableKind kind, const uint8_t* body, int len) {
    const std::shared_ptr<BulkState> b = Live();
    if (!b || s.peerConns_[peerSlot].load() != hConn) return;
    if (s.cfg_.role == Role::Client && !peer_admission::ClientProvedHost()) {
        if (b->preProofSaid.exchange(hConn) != hConn)
            UE_LOGW("net: a bulk message before the host proved itself -- dropped; the rest of this connection's "
                    "are dropped unsaid");
        return;
    }
    const bulk::Peer peer{hConn, peerSlot, s.cfg_.role == Role::Host};
    const uint64_t now = NowMs();
    switch (kind) {
    case ReliableKind::BulkBegin: b->receiver.OnBegin(peer, body, len, now); break;
    case ReliableKind::BulkChunk: b->receiver.OnChunk(peer, body, len, now); break;
    case ReliableKind::BulkEnd:   b->receiver.OnEnd(peer, body, len, now); break;
    default: break;
    }
}

// Any thread. Under the hub's lock, so a Stop that parks the state cannot run between the test and the push.
void Session::BulkHub::ConnClosed(uint32_t hConn) {
    if (hConn == 0) return;
    std::lock_guard<std::mutex> lk(mu_);
    if (!live_) return;
    {
        std::lock_guard<std::mutex> closedLock(live_->closedMutex);
        live_->closed.push_back(hConn);
    }
    live_->closedPending.store(true, std::memory_order_release);
}

// A client broke a rule an honest sender never breaks (bounds apply to clients only). The claim is by the handle the
// message arrived on, so a successor in the same slot is never ended for its predecessor.
void Session::BulkHub::Violation(Session& s, int slot, uint32_t hConn, bool flood, const char* what) {
    // Slot 0 is the host's link on a client: the receiver reports a host's stream as a violation only under the dev red
    // bulk_host_malformed_leave, and the client then does what the host does to a client.
    if (slot == 0 && s.cfg_.role == Role::Client && !flood) {
        UE_LOGW("net: [dev] bulk_host_malformed_leave: leaving the host over its malformed stream (%s)", what);
        bulk::Events().hostLeft.fetch_add(1, std::memory_order_acq_rel);
        s.LeaveHost(EndReason::MalformedTransfer, "malformed bulk transfer from the host");
        return;
    }
    if (slot < 1 || slot >= kMaxPeers) return;
    uint32_t claimed = hConn;
    // GEN: clear -- the claim only; KickClaimed clears the generation after the inbox erase, as Kick does.
    if (!s.peerConns_[slot].compare_exchange_strong(claimed, 0)) return;
    const EndReason code = flood ? EndReason::ReliableFlood : EndReason::MalformedTransfer;
    UE_LOGW("net: slot %d broke a bulk rule (%s) -- ending its link [%s]", slot, what, Describe(code).id);
    bulk::Events().lastClientEnd.store(static_cast<uint8_t>(code), std::memory_order_release);
    bulk::Events().clientEnded.fetch_add(1, std::memory_order_acq_rel);
    if (flood) s.RecordFlood(slot, hConn);
    s.KickClaimed(slot, hConn, code, flood ? "this machine sent more than a player can" : "malformed bulk transfer");
}

void Session::BulkHub::Tick() {
    if (endingOwed_.load(std::memory_order_acquire)) DrainEnding();
    if (!liveFlag_.load(std::memory_order_acquire)) return;
    const std::shared_ptr<BulkState> b = Live();
    if (!b || b->Idle()) return;
    std::vector<uint32_t> gone;
    if (b->closedPending.exchange(false, std::memory_order_acq_rel)) {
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

void Session::BulkHub::WorldChange() {
    const std::shared_ptr<BulkState> b = Live();
    if (!b) return;
    b->receiver.NoteWorldChange();
    b->sender.NoteWorldChange();
}

}  // namespace coop::net
