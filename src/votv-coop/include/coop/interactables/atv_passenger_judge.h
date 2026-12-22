// coop/interactables/atv_passenger_judge.h -- the host's judgement of a client's AtvSeat for one of an ATV's three passenger
// seats. It writes the passenger rows of the host's table (atv_seat_table::SetPassenger) and answers every request; it never
// touches the driver's seat or the syncer, which a rider does not hold. MTA is the precedent for a server-judged entry into a
// vehicle seat by index (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3079-3365). Game thread only.
//
// Two differences from MTA. A driver is required: the use key on an empty ATV is the game's own driver sit, where MTA seats
// a passenger in an empty vehicle (CGame.cpp:3267-3286). And there is no ENTERING state with its abort (:3370-3436): the row
// is written at the accept, and a sit that then fails is given back with a leave.

#pragma once

#include <cstdint>

namespace coop::net { class Session; struct AtvAnswerPayload; struct AtvSeatPayload; }
namespace coop::atv_sync { struct AtvEntry; }

namespace coop::atv_passenger_judge {

// HOST: a client's AtvSeat for a passenger seat (1..3, checked by the dispatcher) arrived: judged, and the verdict sent back.
void OnSeat(const coop::net::AtvSeatPayload& p, uint8_t slot);

// HOST: the verdict on the request of `slot` for passenger seat `p.seat` (1..3) of `e`, an ATV already found live; sends nothing.
// Slot 0 is the host's own player, judged by the same tests with its own pawn in place of a puppet: its boarding module calls this
// itself and reads the verdict. A sit is judged in this order, each failure an existing AtvRefusal: the sender's puppet alive
// (SenderDead, NoBody), the sender's seat bucket (SeatPaced), the ATV within reach (OutOfReach, NoBody, NoTarget), the
// ATV has a driver (NoSeat), the sender sits nowhere (AlreadySeated), then the asked row if it is free, else the first
// free row, else Occupied. A leave clears the row only when the sender owns it (NotOccupant otherwise) and takes no token.
// Every verdict carries the passenger seat: the asked one, or the granted one on an accept.
[[nodiscard]] coop::net::AtvAnswerPayload Judge(coop::net::Session& s, uint8_t slot, const coop::net::AtvSeatPayload& p, coop::atv_sync::AtvEntry& e);

// A rider also gives up its seat on what the host sees of it itself, without waiting for its leave: the death of its puppet
// (MTA's server takes a wasted player out of its vehicle, CGame.cpp:2141-2165) and the fall of its body into a ragdoll.
// Install adds the two listeners, which only record, and is called again every pump tick; Tick, before the ATV lane's own so the
// stamps carry the freed rows, frees the recorded slots' rows on the host through atv_seat_table::FreeRider and costs one test while
// nothing is recorded; OnDisconnect forgets what was recorded.
void Install();
void Tick();
void OnDisconnect();

}  // namespace coop::atv_passenger_judge
