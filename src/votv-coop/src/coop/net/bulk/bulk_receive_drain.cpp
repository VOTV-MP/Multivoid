// coop/net/bulk/bulk_receive_drain.cpp -- the receiver's game-thread half (see coop/net/bulk/bulk_receive.h): the Tick's
// drain of the outbox, the worker's results and the inbound Ends, and the one place a stream's ending is carried out.

#include "coop/net/bulk/bulk_receive.h"

#include "bulk_receive_detail.h"  // co-located

#include "ue_wrap/core/log.h"

#include <iterator>
#include <utility>
#include <vector>

namespace coop::net::bulk {
namespace {

// The log lines the bulk drill reads, each one text in one place.
constexpr char kStreamAppliedLine[] = "bulk: stream %u type %u slot %d applied (%u B, crc 0x%08X)";
constexpr char kStreamEndedLine[] = "bulk: stream %u type %u slot %d ended: %s (%u B)";

// The refusal tally's sender byte: a slot, or none (its line names no slot).
std::uint8_t SenderOf(int slot) { return static_cast<std::uint8_t>(slot < 0 ? RefusalTally::kNoSender : slot); }

}  // namespace

void BulkReceiver::ReleaseCharge_(uint32_t connection, uint64_t charge) {
    if (charge == 0) return;
    std::lock_guard<std::mutex> lk(mu_);
    auto it = conns_.find(connection);
    if (it == conns_.end()) return;
    Conn& c = *it->second;
    c.charged = c.charged > charge ? c.charged - charge : 0;
}

// An End the sender's queue refused goes back to the front of its connection's outbox as an End and nothing else, so
// the next tick offers it again and no End is lost on this path.
void BulkReceiver::Park_(const OutboxEntry& e) {
    OutboxEntry parked;
    parked.peer = e.peer;
    parked.why = e.why;
    parked.hasEnd = true;
    parked.endOnly = true;
    parked.end = e.end;
    std::lock_guard<std::mutex> lk(mu_);
    auto it = conns_.find(e.peer.connection);
    if (it == conns_.end()) return;
    it->second->outbox.push_front(std::move(parked));
    dirty_.store(true, std::memory_order_release);
}

// The game-thread half of a stream's ending: the sink's Aborted, the stream's one line (a refusal, and an end of any type
// but the Save's, go through a tally's rate instead: a sender could otherwise make the log the cost), the charge
// released once the sink call has returned, and the End the sender is owed.
void BulkReceiver::Finish_(OutboxEntry& e, Result* finished) {
    if (!e.endOnly) {
        // A customer's fault in its own Aborted ends no one else's stream: this one still releases its charge and sends
        // its End, and the rest of the drain (the session's teardown among it) still runs.
        if (e.spec) {
            try {
                e.spec->sink->Aborted(e.ref, e.why, finished);
            } catch (...) {
                UE_LOGE("bulk: stream %u type %u -- the sink's Aborted threw; the stream ends anyway", e.ref.id,
                        static_cast<unsigned>(e.ref.type));
            }
        }
        // An applied stream is said once, at INFO: a peer's applied streams are bounded by its flood bucket (8 Begins
        // a second). An end that failed goes through a tally, except the Save's, which is one per join.
        if (e.refusal)
            tally_.Note(SenderOf(e.ref.slot), ReasonName(e.why), RefusalTally::Clock::now());
        else if (e.why == Reason::Applied)
            UE_LOGI(kStreamAppliedLine, e.ref.id, static_cast<unsigned>(e.ref.type), e.ref.slot, e.bytes, e.crc);
        else if (e.ref.type != kTypeSave)
            endTally_.Note(SenderOf(e.ref.slot), ReasonName(e.why), RefusalTally::Clock::now());
        else
            UE_LOGI(kStreamEndedLine, e.ref.id, static_cast<unsigned>(e.ref.type), e.ref.slot, ReasonName(e.why),
                    e.bytes);
        ReleaseCharge_(e.peer.connection, e.charge);
        worker_.Discard(std::move(e.dead));
    }
    if (e.hasEnd && hooks_.queueEnd && !hooks_.queueEnd(e.peer, e.end)) Park_(e);
}

// Under the lock: the connection's outbox, in order, onto `take`; what it dropped and what a host sent malformed since the
// last drain onto `counts` for the caller to say once the lock is released.
void BulkReceiver::TakeOutbox_(Conn& c, std::vector<OutboxEntry>& take, std::vector<ConnCounts>& counts) {
    if (c.endsDropped != 0 || c.malformed != 0) {
        counts.push_back(ConnCounts{c.peer.slot, c.endsDropped, c.malformed, c.malformedWhy});
        c.endsDropped = 0;
        c.malformed = 0;
    }
    for (OutboxEntry& e : c.outbox) take.push_back(std::move(e));
    c.outbox.clear();
}

// Each counted message goes to a tally, which says the first at once and the rest as one line per window.
void BulkReceiver::SayCounts_(const std::vector<ConnCounts>& counts) {
    const RefusalTally::Clock::time_point now = RefusalTally::Clock::now();
    for (const ConnCounts& n : counts) {
        for (uint32_t i = 0; i < n.dropped; ++i)
            tally_.Note(SenderOf(n.slot), "its outbox was full: a message dropped", now);
        for (uint32_t i = 0; i < n.malformed; ++i)
            malformedTally_.Note(SenderOf(n.slot), n.malformedWhy, now);
    }
}

void BulkReceiver::DrainOutbox_(uint32_t onlyConnection) {
    std::vector<OutboxEntry> take;
    std::vector<ConnCounts> counts;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : conns_) {
            if (onlyConnection != 0 && kv.second->peer.connection != onlyConnection) continue;
            TakeOutbox_(*kv.second, take, counts);
        }
    }
    SayCounts_(counts);
    for (OutboxEntry& e : take) Finish_(e, nullptr);
}

// The worker's results, each to its record: a stream whose connection is gone ends Aborted(leaving); a failed one
// ends with its own reason; a non-preWorld one from before a world change ends Aborted(world); else Apply, then the
// End. A false Apply is a failed step the sink cleaned up itself: sink-refused, and no Aborted after it. An Apply that
// throws could not clean up: sink-refused too, and the Aborted runs, with the result.
void BulkReceiver::DrainResults_() {
    std::deque<Posted> take;
    {
        std::lock_guard<std::mutex> lk(mu_);
        take.swap(results_);
    }
    // At most one decoded picture lands per call: the later ones go back to the FRONT of the queue, in order, and the next tick
    // (dirty_ is set again below) takes the next. Every other result is applied as it comes. A heavy result that is dropped
    // without an Apply (its stream ended, or the world changed) does not use up the slot.
    std::deque<Posted> later;
    bool landedHeavy = false;
    for (Posted& p : take) {
        const bool heavy = p.outcome.reason == Reason::Applied && p.outcome.result.heavyApply;
        if (heavy && landedHeavy) {
            later.push_back(std::move(p));
            continue;
        }
        OutboxEntry e;
        bool apply = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = records_.find(p.key);
            if (it == records_.end()) continue;
            Record& r = *it->second;
            if (r.state == State::Ending) {
                e = Detach_(r, Reason::Leaving, false);
            } else if (r.state == State::Validating) {
                if (p.outcome.reason != Reason::Applied) e = Detach_(r, p.outcome.reason, true);
                else if (!r.spec->preWorld && r.gen != gen_) e = Detach_(r, Reason::World, true);
                else {
                    e = Detach_(r, Reason::Applied, true);
                    apply = true;
                }
            } else {
                continue;
            }
        }
        if (apply) {
            if (heavy) landedHeavy = true;
            const TypeSpec* spec = e.spec;
            e.spec = nullptr;  // Aborted does not run after an Apply that returned, whichever way it went
            bool applied = false;
            try {
                applied = spec->sink->Apply(e.ref, p.outcome.result);
            } catch (...) {
                UE_LOGE("bulk: stream %u type %u -- the sink's Apply threw; the stream ends sink-refused", e.ref.id,
                        static_cast<unsigned>(e.ref.type));
                e.spec = spec;
            }
            if (!applied) {
                e.why = Reason::SinkRefused;
                e.end.reason = static_cast<uint8_t>(Reason::SinkRefused);
            }
            Finish_(e, e.spec ? &p.outcome.result : nullptr);
        } else {
            Finish_(e, &p.outcome.result);
        }
    }
    if (!later.empty()) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            results_.insert(results_.begin(), std::make_move_iterator(later.begin()), std::make_move_iterator(later.end()));
        }
        dirty_.store(true, std::memory_order_release);
    }
}

void BulkReceiver::DrainInbox_() {
    std::deque<Inbound> take;
    {
        std::lock_guard<std::mutex> lk(mu_);
        take.swap(inbox_);
        for (auto& kv : conns_) kv.second->inboxed = 0;
    }
    if (!hooks_.inboundEnd) return;
    for (const Inbound& in : take) hooks_.inboundEnd(in.peer, in.end);
}

void BulkReceiver::Tick() {
    if (dirty_.exchange(false, std::memory_order_acq_rel)) {
        DrainOutbox_(0);
        DrainResults_();
        DrainInbox_();
    }
    const RefusalTally::Clock::time_point now = RefusalTally::Clock::now();
    tally_.Flush(now);
    endTally_.Flush(now);
    malformedTally_.Flush(now);
}

}  // namespace coop::net::bulk
