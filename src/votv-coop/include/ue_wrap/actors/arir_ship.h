// ue_wrap/actors/arir_ship.h -- the Ariral ship that shows outside the signal lab (arirShipAppear_C).
//
// The level places one. Its `appear(true)` fades it in, lights its radar point and counts an active event;
// `appear(false)` fades it out. Its own tick ends it for a player who has looked at it, or by daylight. Game thread.

#pragma once

namespace ue_wrap::arir_ship {

// The level's ship, or null while none is loaded.
void* Find();

// Its `visible`: set from the moment it appears to the moment it starts to go. False when it cannot be read.
bool ReadVisible(void* ship, bool& out);

// Runs `appear(true)`. False when the call did not run.
bool Appear(void* ship);

}  // namespace ue_wrap::arir_ship
