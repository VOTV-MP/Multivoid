// coop/session/join_seed.cpp -- see coop/session/join_seed.h.

#include "coop/session/join_seed.h"

#include "coop/dev/row_pen_hold.h"  // [dev] the seed drill's red
#include "coop/net/session.h"
#include "coop/player/row_author.h"

#include "ue_wrap/core/log.h"

namespace coop::join_seed {
namespace {

// The seed's difference per content hash, the list without its untold rows, minus the snapshot: above
// zero that many copies to append, below zero that many to delete. Kept in one map so the lines go out in
// hash order.
std::map<uint64_t, int32_t> Plan(const std::map<uint64_t, int32_t>& live,
                                 const std::map<uint64_t, int32_t>& untold,
                                 const std::map<uint64_t, int32_t>& snap) {
    std::map<uint64_t, int32_t> delta = live;
    for (const auto& [h, c] : untold) delta[h] -= c;
    for (const auto& [h, c] : snap) delta[h] -= c;
    return delta;
}

// The pen's lines a joiner's seed forwards: those the session relayed to the peers ready when they came,
// before this joiner was one of them. A client's own lines never go back to it (the slot's last
// occupant's do).
struct Forward {
    const LaneAdapter* lane;
    coop::net::Session* s;
    int slot;
    coop::row_pen::Author joiner;
    Sent* sent;
};
void ForwardParked(void* ctx, coop::row_pen::Kind kind, const std::vector<uint8_t>& blob, uint64_t hash,
                   const coop::row_pen::Author& author) {
    auto* f = static_cast<Forward*>(ctx);
    if (!author.client || author == f->joiner) return;
    const int n = f->lane->ForwardLine(f->s, f->slot, kind, blob, hash, author);
    if (kind == coop::row_pen::Kind::Append) f->sent->fwdAppends += n;
    else if (kind == coop::row_pen::Kind::Delete) f->sent->fwdDeletes += n;
}

}  // namespace

void Seeder::Capture(int peerSlot) {
    if (peerSlot <= 0 || peerSlot >= coop::players::kMaxPeers) return;
    SlotSnap& snap = snaps_[peerSlot];
    snap = SlotSnap{};
    if (!a_.HashArray(snap.counts)) {
        UE_LOGW("%s: join snapshot for slot %d unreadable -- no seed", a_.name, peerSlot);
        return;
    }
    snap.valid = true;
    if (a_.AtCut) {
        snap.opAt = a_.AtCut();
        UE_LOGI("%s: join snapshot for slot %d (%zu distinct hashes, op=%llu)", a_.name, peerSlot,
                snap.counts.size(), static_cast<unsigned long long>(snap.opAt));
    } else {
        UE_LOGI("%s: join snapshot for slot %d (%zu distinct hashes)", a_.name, peerSlot,
                snap.counts.size());
    }
}

bool Seeder::Captured(int peerSlot) const {
    return peerSlot >= 0 && peerSlot < coop::players::kMaxPeers && snaps_[peerSlot].valid;
}

void Seeder::Cancel(int peerSlot) {
    if (peerSlot <= 0 || peerSlot >= coop::players::kMaxPeers) return;
    snaps_[peerSlot] = SlotSnap{};
    seededOnce_[peerSlot] = false;
    owed_.Clear(peerSlot);
    owedUpTo_[peerSlot] = 0;
}

void Seeder::SeedForSlot(coop::net::Session* s, int peerSlot, bool listHere) {
    if (peerSlot <= 0 || peerSlot >= coop::players::kMaxPeers) return;
    if (!s || !s->connected()) return;
    if (!snaps_[peerSlot].valid) {
        // No snapshot = no save-baseline knowledge; seeding the full list would
        // duplicate the joiner's save copy. Loud only at the slot's FIRST replay
        // (ConnectReplayForSlot re-fires on every mid-session world-change
        // re-announce, where a consumed snapshot is normal).
        if (!seededOnce_[peerSlot])
            UE_LOGW("%s: no join snapshot for slot %d -- seed skipped", a_.name, peerSlot);
        return;
    }
    seededOnce_[peerSlot] = true;
    if (owed_.Has(peerSlot)) return;  // a second announce: the pen's length at the first stands
    if (!listHere) {
        if (coop::dev::row_pen_hold::OwedOffRed()) {   // [dev] the red: no seed, now or later
            snaps_[peerSlot].valid = false;
            UE_LOGW("%s: [dev] the seed for slot %d is dropped, the list is away", a_.name, peerSlot);
            return;
        }
        owed_.Set(peerSlot);
        owedUpTo_[peerSlot] = a_.Pen().Parked();
        UE_LOGI("%s: the seed for slot %d waits, the list is away (%zu line(s) parked)", a_.name, peerSlot,
                owedUpTo_[peerSlot]);
        return;
    }
    Send(s, peerSlot, a_.Pen().Parked());
}

void Seeder::RunOwed(coop::net::Session* s) {
    const coop::players::SlotMask owed = owed_;
    owed_.ClearAll();
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (owed.Has(slot)) Send(s, slot, owedUpTo_[slot]);
}

void Seeder::DropOwed() {
    if (owed_.Any()) UE_LOGW("%s: a new database -- the seeds owed to joiners are dropped with it", a_.name);
    owed_.ClearAll();
}

void Seeder::Send(coop::net::Session* s, int peerSlot, size_t upTo) {
    SlotSnap& snap = snaps_[peerSlot];
    if (!s || !s->connected() || !snap.valid) return;

    std::map<uint64_t, int32_t> cur;
    if (!a_.HashArray(cur)) {
        snap.valid = false;
        UE_LOGW("%s: array unreadable at seed time for slot %d -- no seed", a_.name, peerSlot);
        return;
    }

    std::map<uint64_t, int32_t> untold;
    if (a_.Untold) a_.Untold(untold);
    std::map<uint64_t, int32_t> delta = Plan(cur, untold, snap.counts);
    if (a_.Mask) a_.Mask(peerSlot, snap.opAt, delta);

    Sent sent;
    for (const auto& [h, d] : delta) {
        if (d > 0)      sent.appends += a_.SendAppendToSlot(s, peerSlot, h, d);
        else if (d < 0) sent.deletes += a_.SendDeleteToSlot(s, peerSlot, h, -d);
    }
    // The pen's lines the session skipped for this joiner follow the difference: without them the joiner
    // would never hold the rows the host has yet to drain into its own list.
    Forward fwd{&a_, s, peerSlot, coop::players::RowAuthorOf(static_cast<uint8_t>(peerSlot)), &sent};
    a_.Pen().ForEachParked(upTo, &ForwardParked, &fwd);

    const char* more = a_.AfterSeed ? a_.AfterSeed(s, peerSlot, sent) : "";
    const int appends = sent.appends + sent.fwdAppends;
    const int deletes = sent.deletes + sent.fwdDeletes;
    if (appends || deletes || *more)
        UE_LOGI("%s: seed slot=%d +%d/-%d rows%s (%d/%d of them from the pen)", a_.name, peerSlot, appends,
                deletes, more, sent.fwdAppends, sent.fwdDeletes);
    snap.valid = false;  // consume-once
}

void Seeder::Reset() {
    for (int i = 0; i < coop::players::kMaxPeers; ++i) {
        snaps_[i] = SlotSnap{};
        owedUpTo_[i] = 0;
        seededOnce_[i] = false;
    }
    owed_.ClearAll();
}

bool RunSelfTest() {
    // Engine-free: the plan of eight cases covering multiset counts, gap append and deletion, a
    // net-zero edit, both signs at once, and rows not yet told.
    struct Case {
        const char* name;
        std::map<uint64_t, int32_t> snap, cur;
        std::map<uint64_t, int32_t> wantAppend, wantDelete;
        std::map<uint64_t, int32_t> untold{};
    };
    const Case cases[] = {
        {"gap-append", {{1, 1}}, {{1, 1}, {2, 1}}, {{2, 1}}, {}},
        {"gap-deletion", {{1, 1}, {2, 1}}, {{1, 1}}, {}, {{2, 1}}},
        {"multiset-two-identical", {{7, 1}}, {{7, 3}}, {{7, 2}}, {}},
        {"multiset-remove-one-of-two", {{7, 2}}, {{7, 1}}, {}, {{7, 1}}},
        {"net-zero-author-and-delete", {{1, 1}}, {{1, 1}}, {}, {}},
        {"both-signs", {{1, 2}, {2, 1}}, {{1, 1}, {3, 1}}, {{3, 1}}, {{1, 1}, {2, 1}}},
        {"untold-new-row-left-out", {{1, 1}}, {{1, 1}, {2, 1}, {3, 1}}, {{2, 1}}, {}, {{3, 1}}},
        {"untold-row-the-save-holds-deleted", {{1, 1}, {2, 1}}, {{1, 1}, {2, 1}}, {}, {{2, 1}}, {{2, 1}}},
    };
    bool pass = true;
    for (const Case& c : cases) {
        std::map<uint64_t, int32_t> gotA, gotD;
        for (const auto& [h, d] : Plan(c.cur, c.untold, c.snap)) {
            if (d > 0) gotA[h] = d;
            else if (d < 0) gotD[h] = -d;
        }
        const bool ok = (gotA == c.wantAppend) && (gotD == c.wantDelete);
        if (!ok) pass = false;
        UE_LOGI("join_seed selftest: %s %s", ok ? "PASS" : "FAIL", c.name);
    }
    UE_LOGI("join_seed selftest: %s (8 cases)", pass ? "ALL PASS" : "FAILURES");
    return pass;
}

}  // namespace coop::join_seed
