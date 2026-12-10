// coop/shots/shot_ring.cpp -- see coop/shots/shot_ring.h.

#include "coop/shots/shot_ring.h"

#include "coop/net/peer_lag.h"
#include "coop/shots/shot_rows.h"

namespace coop::shots::ring {
namespace {

// A shot that lives until its blast and has none to wait for: its report was refused, or its blast already happened. It
// never expires by time, so the ring lets it go first when it needs a place.
bool Settled(const Entry& e) {
    const Row* row = FindRow(e.row);
    return row && row->entryLifeMs == kUntilBlast && (e.status == Status::Refused || e.blastSpent);
}

}  // namespace

bool Expired(const Entry& e, uint64_t nowMs) {
    const Row* row = FindRow(e.row);
    if (!row || row->entryLifeMs == kUntilBlast) return false;
    return nowMs > e.judgedAtMs + row->entryLifeMs + static_cast<uint64_t>(coop::net::peer_lag::kRetransmitSlackMs);
}

Entry* Ring::Find(uint16_t seq) {
    for (size_t i = 0; i < n_; ++i)
        if (e_[i].seq == seq) return &e_[i];
    return nullptr;
}

void Ring::Erase(size_t i) {
    for (size_t j = i + 1; j < n_; ++j) e_[j - 1] = e_[j];
    --n_;
}

void Ring::NoteExpired(uint64_t nowMs) {
    for (size_t i = 0; i < n_; ++i) {
        if (e_[i].expiryNoted || !Expired(e_[i], nowMs)) continue;
        e_[i].expiryNoted = true;
        ++expired_;
    }
}

size_t Ring::TakeExpired(uint64_t nowMs) {
    NoteExpired(nowMs);
    const size_t n = expired_;
    expired_       = 0;
    return n;
}

Entry& Ring::Add(const Entry& e, uint64_t nowMs) {
    if (n_ == kCap) {
        // An entry that has reached its end is counted before it can be the victim.
        NoteExpired(nowMs);
        size_t victim = n_;
        for (size_t i = 0; i < n_ && victim == n_; ++i)
            if (e_[i].expiryNoted || Settled(e_[i])) victim = i;
        for (size_t i = 0; i < n_ && victim == n_; ++i) {
            const Row* row = FindRow(e_[i].row);
            if (row && row->kind == Kind::Hitscan) victim = i;
        }
        Erase(victim == n_ ? 0 : victim);
    }
    e_[n_] = e;
    return e_[n_++];
}

size_t Ring::OpenUntilBlast() const {
    size_t open = 0;
    for (size_t i = 0; i < n_; ++i) {
        if (e_[i].status != Status::Judged || e_[i].blastSpent) continue;
        const Row* row = FindRow(e_[i].row);
        if (row && row->entryLifeMs == kUntilBlast) ++open;
    }
    return open;
}

}  // namespace coop::shots::ring
