// coop/shots/shot_ring.h -- the host's ring of the shots one client's reports named, kept so a later hit or blast can be
// judged against the shot it belongs to. One ring per slot, 128 entries, oldest first. An entry holds what the report said
// of the shot (its place, aim and end), when the host received it, how many hits it may still take, how many entries the
// judge may still look at and whether its blast has happened. A shot the judge refused is kept too, marked refused, so a hit
// that names it is refused for that reason and not as an unknown shot. When the ring is full the entry that goes is the
// first expired one, else the oldest of a hitscan row, else the oldest. A row whose shot lives until its blast holds at most
// kUntilBlastLiveCap live entries (a judged shot whose blast has not happened); the judge refuses the next. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::shots::ring {

enum class Status : uint8_t { Judged, Refused };

struct Entry {
    uint16_t seq        = 0;  // the shot's number, never 0
    uint8_t  row        = 0;  // its row's id
    Status   status     = Status::Judged;
    uint8_t  hitsLeft   = 0;  // how many more hits the shot may count, from the row's total
    uint8_t  attemptsLeft = 0; // entries the judge may still look at, applied or refused: twice the row's hits
    bool     blastSpent = false;
    float    origin[3]  = {};
    float    dir[3]     = {};
    float    end[3]     = {};
    uint64_t judgedAtMs = 0;  // the report's arrival at the host
};

inline constexpr size_t kCap = 128;

// How many shots that live until their blast one slot may have open at once.
inline constexpr size_t kUntilBlastLiveCap = 16;

// Whether `e` can no longer be named at `nowMs`: its row's entry life and the retransmit slack have passed. A row whose
// shot lives until its blast never expires.
bool Expired(const Entry& e, uint64_t nowMs);

class Ring {
public:
    // The entry of shot `seq`, or null.
    Entry* Find(uint16_t seq);

    // Add `e`, making room when the ring is full (see the file header); returns the stored entry. The caller has checked
    // that the seq is not in the ring.
    Entry& Add(const Entry& e, uint64_t nowMs);

    // The judged shots of a row that lives until its blast whose blast has not happened.
    size_t OpenUntilBlast() const;

    // Whether the next Add pushes an entry out.
    bool Full() const { return n_ == kCap; }

    size_t Size() const { return n_; }

private:
    void Erase(size_t i);

    Entry  e_[kCap];
    size_t n_ = 0;
};

}  // namespace coop::shots::ring
