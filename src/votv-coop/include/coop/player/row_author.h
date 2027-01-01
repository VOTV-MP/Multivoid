// coop/player/row_author.h -- who a lane's line is from, as its pen counts it (coop/row_pen/row_pen.h, which knows
// nothing of the roster).

#pragma once

#include "coop/row_pen/row_pen.h"

#include <cstdint>

namespace coop::players {

// The author of a line from `senderSlot`, with the occupant the roster has in that slot now, so ask as the line
// arrives. Slot 0 is the host; every other one is a client, and a slot out of range has occupant 0. Game thread.
coop::row_pen::Author RowAuthorOf(uint8_t senderSlot);

}  // namespace coop::players
