// coop/row_pen/row_pen.h -- a lane's holding pen for inbound lines that cannot apply yet: deletes that came
// before their row, and every line that came while the lane could not take it. A lane holds its own pen; it
// owns the parse and the apply and hands them in through callbacks, so nothing here reads what the rows are
// of. A lane's pen is used on the game thread only: nothing here locks.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace coop::row_pen {

using Clock = std::chrono::steady_clock;

// What a parked line does to the lane's rows.
enum class Kind : uint8_t { Append, Delete, Order };

using ApplyDeleteFn = bool (*)(uint64_t hash);
using ReplayFn = bool (*)(Kind kind, const std::vector<uint8_t>& blob, uint64_t hash, uint8_t senderSlot);
using VisitFn = void (*)(void* ctx, Kind kind, const std::vector<uint8_t>& blob, uint64_t hash, uint8_t senderSlot);

class RowPen {
public:
    // `lane` is the name the pen's log lines start with; the pointer is kept, not the text copied.
    explicit RowPen(const char* lane) : lane_(lane) {}
    RowPen(const RowPen&) = delete;
    RowPen& operator=(const RowPen&) = delete;

    // Hold a delete that found no row of its content. A delete is held exactly when it did not match, so a
    // stream of attacker-chosen hashes grows the pen at line rate, and the time bounds it in time but not in
    // rate: past the bound a delete is refused, not the oldest evicted, since eviction would let a flood push
    // out the legitimate not-yet-arrived-row delete the pen exists to hold; the first refusal of an episode is
    // said, and the count when a hold is taken again or the pen clears. Legitimate entries are the deletes
    // racing an append that has not landed yet, a handful within one hold. False when refused.
    bool HoldDelete(uint64_t hash, uint8_t senderSlot, Clock::time_point now);

    // Whether an arriving append of this content meets a held delete; the delete goes with it.
    bool ConsumeDelete(uint64_t hash);

    // The held deletes past their time go, each said.
    void ExpireDeletes(Clock::time_point now);

    // A held delete's clock stands still while its append may be waiting for the lane: the lane stops
    // expiring while anything is parked or it cannot take a line, and on its way back gives every held
    // delete a full hold again, from now.
    void RestampDeletes(Clock::time_point now);

    // Offer each held delete to `apply` again: true when it found its row and applied, which retires it.
    void RetryDeletes(ApplyDeleteFn apply);

    size_t HeldDeletes();

    // The lines that came while the lane could not take them, kept in the order they came, an append, a delete
    // and an order line alike, since each is a step of the lane's rows the next one assumes. An order line
    // right behind one of the same sender's replaces it, as the newer order the older one. Past the bounds
    // (lines and bytes) a line is refused, not an older one evicted; the first refusal of an episode is said,
    // and the count when the episode ends. `hash` names an append's or a delete's row. False when refused.
    bool Park(Kind kind, std::vector<uint8_t>&& blob, uint64_t hash, uint8_t senderSlot);

    // Hand at most `budget` parked lines back in order, each taken out before its replay, until `replay`
    // answers false -- the lane cannot take it again -- which puts that line back at the head. A Clear inside
    // a replay ends the drain with nothing put back. Returns the lines replayed.
    size_t Drain(ReplayFn replay, size_t budget);

    size_t Parked();

    // Visit the first `upTo` parked lines in the order they came, without taking them out.
    void ForEachParked(size_t upTo, VisitFn fn, void* ctx);

    // [dev] Whether an append of this row waits among the parked lines.
    bool ParkedAppend(uint64_t hash);

    // Both kinds of waiting line go: the rows they are of were replaced, or the session ended. Returns the
    // parked lines dropped.
    size_t Clear();

private:
    struct Tomb { uint64_t hash; Clock::time_point until; };
    struct Line { Kind kind; std::vector<uint8_t> blob; uint64_t hash; uint8_t senderSlot; };

    void SayTombsRefused();
    void SayRefused();

    const char* const lane_;
    std::vector<Tomb> tombs_;
    size_t tombsRefused_ = 0;   // the held deletes refused this episode, said when the next is held or the pen clears
    std::deque<Line> lines_;
    size_t bytes_ = 0;          // the parked blobs' bytes
    size_t refused_ = 0;        // the lines refused this episode, said when it ends
    uint32_t clears_ = 0;       // Clear's count, which a drain reads around each replay
};

// The pen's selftest (row_pen_selftest.cpp): pinned lines, time passed in, no engine. Once a process.
bool RunSelftest();

}  // namespace coop::row_pen
