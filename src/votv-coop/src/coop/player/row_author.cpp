// coop/player/row_author.cpp -- see coop/player/row_author.h.

#include "coop/player/row_author.h"

#include "coop/player/roster_ledger.h"

namespace coop::players {

coop::row_pen::Author RowAuthorOf(uint8_t senderSlot) {
    // The ledger answers a slot out of range with its empty row, whose number is 0.
    return {senderSlot, coop::roster_ledger::Get(senderSlot).originContext, senderSlot != 0};
}

}  // namespace coop::players
