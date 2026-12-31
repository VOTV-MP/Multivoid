// coop/row_pen/row_pen.h -- a lane's holding pen for inbound lines that cannot apply yet: deletes that came
// before their row, and every line that came while the lane could not take it. A lane holds its own pen; it
// owns the parse and the apply and hands them in through callbacks, so nothing here reads what the rows are
// of. A lane's pen is used on the game thread only: nothing here locks.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <vector>

namespace coop::row_pen {

using Clock = std::chrono::steady_clock;

// What a parked line does to the lane's rows.
enum class Kind : uint8_t { Append, Delete, Order };

// Whose line it is: the sender's slot and which occupant of that slot, so a slot's next occupant is another
// author. `client` says the sender is a client, whom the bounds are for.
struct Author {
    uint8_t slot = 0;
    uint8_t occupant = 0;
    bool client = false;
    bool operator==(const Author& o) const { return slot == o.slot && occupant == o.occupant && client == o.client; }
};

using ApplyDeleteFn = bool (*)(uint64_t hash);
using ReplayFn = bool (*)(Kind kind, const std::vector<uint8_t>& blob, uint64_t hash, const Author& author);
using VisitFn = void (*)(void* ctx, Kind kind, const std::vector<uint8_t>& blob, uint64_t hash,
                         const Author& author);
// Why the lane's rows wait, in the lane's own words. Asked only when it is said.
using WhyFn = const char* (*)();

class RowPen {
public:
    // `lane` is the name the pen's log lines start with; the pointer is kept, not the text copied.
    RowPen(const char* lane, WhyFn why);
    RowPen(const RowPen&) = delete;
    RowPen& operator=(const RowPen&) = delete;

    // Hold a delete that found no row of its content. A delete is held exactly when it did not match, so a
    // stream of attacker-chosen hashes grows the pen at line rate, and the time bounds it in time but not in
    // rate: past a bound, of one client or of all of them, a client's delete is refused, not the oldest
    // evicted, since eviction would let a flood push out the legitimate not-yet-arrived-row delete the pen
    // exists to hold. The host's is never refused. The first refusal of an episode is said, and the count when
    // no delete is held any more or the pen clears. False when refused.
    bool HoldDelete(uint64_t hash, const Author& author, Clock::time_point now);

    // Whether an arriving append of this content meets a held delete; the delete goes with it.
    bool ConsumeDelete(uint64_t hash);

    // The held deletes' clock, once a tick of the lane. `waiting` says that anything is parked or the lane
    // cannot take a line: a held delete's append may be among those lines, so the clock stands still, and at
    // the first tick after it every held delete has a full hold again. Else the ones past their time go, looked
    // for and said once a second at most, however fast they come.
    void TickDeletes(bool waiting, Clock::time_point now);

    // Offer each held delete to `apply` again: true when it found its row and applied, which retires it.
    void RetryDeletes(ApplyDeleteFn apply);

    size_t HeldDeletes();

    // The lines that came while the lane could not take them, kept in the order they came, an append, a delete
    // and an order line alike, since each is a step of the lane's rows the next one assumes. An order line
    // right behind one of the same author's replaces it, as the newer order the older one. A client's line past
    // a bound (lines and bytes for appends and orders, a number for deletes; of one author or of all clients)
    // is refused, not an older one evicted; the host's is never refused. The first refusal of an episode is
    // said, and the count when the episode ends. `hash` names an append's or a delete's row. False when
    // refused.
    bool Park(Kind kind, std::vector<uint8_t>&& blob, uint64_t hash, const Author& author);

    // Hand parked lines back in order, each taken out before its replay, until `replay` answers false -- the
    // lane cannot take it again -- which puts that line back at the head. At most `budget` of them, and one
    // `budget` more at each call of a stretch, so no rate of arrival keeps a lane waiting that can take its
    // lines. A Clear inside a replay ends the drain with nothing put back. Returns the lines replayed.
    size_t Drain(ReplayFn replay, size_t budget);

    size_t Parked();

    // The lines Park ever took in, over the process.
    uint64_t EverParked() const;

    // Visit the first `upTo` parked lines in the order they came, without taking them out.
    void ForEachParked(size_t upTo, VisitFn fn, void* ctx);

    // [dev] Whether an append of this row waits among the parked lines.
    bool ParkedAppend(uint64_t hash);

    // Both kinds of waiting line go: the rows they are of were replaced, or the session ended. Returns the
    // parked lines dropped.
    size_t Clear();

private:
    struct Tomb { uint64_t hash; Clock::time_point until; Author author; };
    struct Line { Kind kind; std::vector<uint8_t> blob; uint64_t hash; Author author; };
    // What waits of one author, or of all clients: appends and orders with their blobs' bytes, waiting
    // deletes, held deletes.
    struct Count { size_t lines = 0, bytes = 0, deletes = 0, held = 0; };

    // The one place a count changes: every line and held delete that goes in or out passes here.
    void Tally(const Author& author, ptrdiff_t lines, ptrdiff_t bytes, ptrdiff_t deletes, ptrdiff_t held);
    void TallyLine(const Line& line, ptrdiff_t sign);
    Count CountOf(const Author& author) const;
    // The bound a line of this author would pass, or null when it fits. `bytes` is what it adds to the bytes.
    const char* LineBound(const Author& author, Kind kind, ptrdiff_t bytes, bool replaces) const;
    const char* HoldBound(const Author& author) const;
    void ExpireDeletes(Clock::time_point now);
    void SayWait(const Author& author);
    void EndStretch(bool wentIn);
    void SayTombsRefused();
    void SayRefused();

    const char* const lane_;
    const WhyFn why_;
    std::vector<Tomb> tombs_;   // in the order they came, so the first is the first to expire
    bool stood_ = false;        // the deletes' clock stood still at the last tick
    Clock::time_point nextExpiry_{};
    size_t tombsRefused_ = 0;   // the held deletes refused this episode, said when none is held or the pen clears
    std::deque<Line> lines_;
    std::map<uint32_t, Count> counts_;   // by author; an author with nothing waiting or held has no entry
    Count clients_;                      // the clients' entries summed
    size_t refused_ = 0;        // the lines refused this episode, said when it ends
    uint32_t clears_ = 0;       // Clear's count, which a drain and a retry read around each callback
    uint64_t everParked_ = 0;
    // A stretch is the time the pen is not empty.
    Clock::time_point since_{};
    size_t turns_ = 0;          // the drains of this stretch since a line was last put back
    size_t drained_ = 0;        // the lines replayed in this stretch
    bool waitSaid_ = false;     // why they wait was said in this stretch
};

// The pen's selftest (row_pen_selftest.cpp): pinned lines, time passed in, no engine. Once a process.
bool RunSelftest();

}  // namespace coop::row_pen
