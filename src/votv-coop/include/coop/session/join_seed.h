// coop/session/join_seed.h -- the join SEED of the lanes that keep a list on the host: signal_sync,
// email_sync and meadow_db_sync.
//
// THE GAP IT CLOSES: SendReliable and the host relay skip a slot that is not world-ready, and by
// design do not queue for it, since queueing pre-world lines would duplicate the connect replay. So
// a line broadcast during a joiner's load window never reaches it. The cure is a per-slot SEED: at
// the cut of the joiner's save a snapshot of the list, at its world-ready the difference, to that
// slot only, and behind it the lines of the lane's pen that were relayed before the joiner was
// ready. A list that cannot be read at world-ready (the host is between two worlds) leaves the seed
// OWED, and the lane runs it once the list is back. Game thread throughout.

#pragma once

#include "coop/player/slot_mask.h"
#include "coop/row_pen/row_pen.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace coop::net { class Session; }

namespace coop::join_seed {

// What one seed sent: the list's difference, and the pen's lines behind it.
struct Sent {
    int appends = 0;
    int deletes = 0;
    int fwdAppends = 0;
    int fwdDeletes = 0;
};

// Per-lane callbacks. All run on the game thread.
struct LaneAdapter {
    const char* name;  // for logs, e.g. "signal_sync"

    // Read the lane's CURRENT list as a content-hash multiset. Return false if any row is unreadable
    // (the caller fails the whole capture or seed).
    bool (*HashArray)(std::map<uint64_t, int32_t>& out);

    // Takes out of the difference `delta` what reaches `peerSlot` without the seed, told apart by the
    // line count at the cut. Null when the lane has no waiting lines of its own.
    void (*Mask)(int peerSlot, uint64_t opAtCut, std::map<uint64_t, int32_t>& delta);

    // The rows of the list that no peer has been told of: the lane's next poll broadcasts them, so the
    // seed leaves them out. Null when the lane's writers tell at once.
    void (*Untold)(std::map<uint64_t, int32_t>& out);

    // Send `count` append copies of the row whose content hash is `hash` to
    // `peerSlot`. Returns the number actually sent (a raced-away row -- the
    // store moved since capture -- legitimately sends 0).
    int (*SendAppendToSlot)(coop::net::Session* s, int peerSlot, uint64_t hash,
                            int32_t count);

    // Send `count` hash-keyed deletes to `peerSlot`. Returns the number sent.
    int (*SendDeleteToSlot)(coop::net::Session* s, int peerSlot, uint64_t hash,
                            int32_t count);

    // The lane's pen: the inbound lines that cannot apply yet.
    coop::row_pen::RowPen& (*Pen)();

    // Send one waiting line of the pen on to the joiner. Returns 1 when it went, else 0.
    int (*ForwardLine)(coop::net::Session* s, int peerSlot, coop::row_pen::Kind kind,
                       const std::vector<uint8_t>& blob, uint64_t hash, const coop::row_pen::Author& author);

    // The lane's line count, kept with the snapshot for Mask. Null when it has none.
    uint64_t (*AtCut)();

    // What the lane sends or counts behind the rows; returns what that adds to the seed's log line, or
    // "". Null when nothing follows.
    const char* (*AfterSeed)(coop::net::Session* s, int peerSlot, const Sent& sent);
};

// One instance per lane (static in the lane's TU).
class Seeder {
public:
    explicit Seeder(const LaneAdapter& a) : a_(a) {}

    // save_transfer OnRequest: snapshot what the joiner's save will contain, as a content-hash
    // MULTISET of the lane's list. It runs in the same game-thread callback that decides the
    // save's contents, and an unreadable list fails the WHOLE capture -- no seed beats a wrong
    // seed.
    void Capture(int peerSlot);

    // Teardown (save_transfer's cancel site + the lane's OnDisconnect).
    void Cancel(int peerSlot);

    // The ready edge: send the difference to the joiner, consuming the snapshot; while the list is
    // away (`listHere` false: it cannot be read, or the lane has not read it) the seed is owed
    // instead. Called from subsystems::ConnectReplayForSlot, in the SAME drain
    // case that runs BeforeSlotReady (the lanes tell the ready peers all their lists hold) and then
    // MarkSlotWorldReady, so no game-thread-authored broadcast comes between: what was told before is
    // not told to the joiner, and the seed reads the list. A row a refused send left untold is left out
    // (Untold); the next poll broadcasts it to all, the joiner included. The no-snapshot warning fires
    // once per slot, because a cave-travel re-announce re-runs the replay with no snapshot.
    void SeedForSlot(coop::net::Session* s, int peerSlot, bool listHere);

    // Whether a seed waits for the list.
    bool HasOwed() const { return owed_.Any(); }

    // The owed seeds. The lane calls it once its list is back, before it drains or broadcasts.
    void RunOwed(coop::net::Session* s);

    // The owed seeds dropped, with the list a load replaced.
    void DropOwed();

    // Whether `peerSlot`'s snapshot is taken and not yet seeded: a row authored now reaches that joiner by the
    // seed, not in its save.
    bool Captured(int peerSlot) const;

    void Reset();  // whole-session teardown

private:
    struct SlotSnap {
        std::map<uint64_t, int32_t> counts;
        uint64_t opAt = 0;
        bool valid = false;
    };
    // The seed of `peerSlot`, with the first `upTo` lines of the pen behind it.
    void Send(coop::net::Session* s, int peerSlot, size_t upTo);

    const LaneAdapter& a_;
    SlotSnap snaps_[coop::players::kMaxPeers];
    coop::players::SlotMask owed_;
    // The pen's length at an owed slot's world-ready: the session relayed every later line to it.
    size_t owedUpTo_[coop::players::kMaxPeers] = {};
    bool seededOnce_[coop::players::kMaxPeers] = {};
};

// Deterministic delta-math selftest (engine-free): multiset counts, gap-deletion,
// both-signs, untold rows. Logs "join_seed selftest: PASS|FAIL ..." lines; returns pass.
// Run in the smoke via VOTVCOOP_RUN_SEED_SELFTEST=1.
bool RunSelfTest();

}  // namespace coop::join_seed
