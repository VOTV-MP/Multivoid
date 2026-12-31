// ue_wrap/devices/atv_passenger_seat.h -- a player's seat on an ATV through the game's own chair sit (mainPlayer_C::sit) on
// a sitBox_C attached to the ATV. The game has no passenger seat of its own: its sit attaches the player to the box's
// actor, takes the player's movement and turns the mouse into a head turn, and the player's own dismount key runs its
// `unsit`, which sets the player down at the box's get-off point.
// Engine-wrapper layer: each call marshals the game's own functions and fields, with no coop state. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::atv_passenger_seat {

// A sitBox_C at `loc`/`rot`, attached to the ATV where it stands, whose get-off point is 120 cm to the ATV's right and
// whose use icon is off. Null when the class is not loaded, the spawn fails or the attach fails.
void* SpawnSitBox(void* atv, const FVector& loc, const FRotator& rot);

// The player's own sit on `atv` at `box` (mainPlayer_C::sit with no sitting component). The sit refuses itself, with
// the game's hint, when the ATV moves faster than 2 m/s, lies tipped, or a trace from the player to the box is
// blocked. That trace ignores the ATV alone, so a kerfur beside it (waiting to ride, or standing where it got off) blocks it:
// with `pastKerfurs` the kerfurs within 3 m of the box have no collision while the call runs. True when the call ran;
// ReadMainPlayerSittingOn says whether it took.
bool Sit(void* player, void* atv, void* box, bool pastKerfurs);

// The player's own `unsit`: detached, set down at the box's get-off point, walking again. True when the call ran.
bool Unsit(void* player);

}  // namespace ue_wrap::atv_passenger_seat
