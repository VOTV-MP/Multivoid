// coop/dev/ask_stuck_drill_pause.h -- what the two halves of the waiting rows' arms share (private to them): the held
// lane, the rows one peer makes, and how the drill's rows are read back.

#pragma once

#include "ask_stuck_drill_detail.h"

#include "coop/dev/row_pen_hold.h"

#include <cstddef>
#include <cstdint>

namespace coop::dev::ask_stuck_drill::detail::pause {

namespace Hold = coop::dev::row_pen_hold;

inline constexpr size_t kPauseRows = 256;     // the waiting rows at which a lane says why they wait
inline constexpr int kHostRows = 300;         // made by the host under the guest's hold
inline constexpr int kGuestRows = 257;        // made by the guest under the host's hold

bool Rejoins();        // pause_rejoin: the guest joins again while the rows wait
bool HostHolds();      // pause_host and pause_rejoin: the host holds its signal lane and the guest makes the rows
bool Mails();
Hold::Lane HeldLane();
// The rows and deletes waiting in this peer's held lane, and the deletes it holds for a row that has not come.
size_t Waiting();
size_t Held();

// The drill's rows standing here against rows first..last, each once: `wrong` is the first n that is otherwise, `how`
// what is wrong with it; 0 when none is.
struct Standing {
    size_t rows = 0;
    int wrong = 0;
    const char* how = "";
};
Standing ReadStanding(int first, int last);

// The rows, made by the peer that does not hold: at most one a call, a fixed time apart, so no poll of the maker's lane
// reads a batch as a save's load. Null while it goes well, else why the game took no row. RowsMade counts them.
const char* MakeNext();
int RowsMade();

void ResetGuestSteps();   // ask_stuck_drill_pause_guest.cpp: the guest's steps back to the first

}  // namespace coop::dev::ask_stuck_drill::detail::pause
