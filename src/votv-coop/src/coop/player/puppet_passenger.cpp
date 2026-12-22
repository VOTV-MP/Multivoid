// coop/player/puppet_passenger.cpp -- see coop/player/puppet_passenger.h.

#include "coop/player/puppet_passenger.h"

#include "coop/interactables/atv_seat_table.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_seat.h"

#include <cstdint>

namespace coop::puppet_passenger {
namespace {

// A passenger row's change, on every peer: another peer's slot that fills the row is seated at the row's seat, one that leaves
// it is let go, unless its body's target has since moved to another seat. The row's own slot on this peer is the player itself
// and is never a puppet. A rider moving from one row to another arrives as the leave of the first row and then the fill of the
// second, which the stamp's apply orders that way.
void OnSeatChange(const coop::atv_seat_table::Change& c) {
    if (c.kind != coop::atv_seat_table::Kind::Passenger) return;
    const uint8_t self = coop::players::Registry::Get().LocalPeerId();
    const auto another = [self](uint8_t slot) { return slot != coop::players::kPeerIdUnknown && slot != self; };
    if (another(c.passengerBefore) && c.passengerBefore != c.passengerAfter)
        coop::puppet_seat::Clear(c.passengerBefore, *c.key, c.seat);
    if (another(c.passengerAfter)) coop::puppet_seat::Set(c.passengerAfter, *c.key, c.seat);
}

}  // namespace

void Install() { coop::atv_seat_table::OnChange(&OnSeatChange); }

}  // namespace coop::puppet_passenger
