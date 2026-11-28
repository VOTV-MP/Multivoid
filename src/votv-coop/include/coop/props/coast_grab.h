// coop/props/coast_grab.h -- a client can take a prop the host is still coasting.
//
// A prop nobody holds that moves (dropped, thrown, born falling, floating) coasts on the host until it rests, and a
// client's copy is parked with its physics off meanwhile (coop/props/prop_drive_stream). A prop's lookAt answers only
// while its body simulates, and the player's use picks up only what it looks at, so a client could not select or take a
// dropped trash bag or floppy disc for the seconds until it rested, nor ever a bag bobbing in water, which never rests
// (Ghezra/Multivoid issue 45). Now the copy this player looks at gets its physics back and the stream yields it, so the
// next lookAt answers and a press of use takes it; the hold's first pose ends the host's coast as any hand's does. A
// copy looked away from without being taken goes back to the host's coast and asks the host where it rests. The grab's
// prelude (prop_C::playerGrabbed_pre) yields too, for a grab with no look before it. CLIENT, game thread.

#pragma once

namespace coop::coast_grab {

// Registers the watch, retried until the gate takes it; then reads this player's look-at each tick. Game thread.
void Tick();

void OnDisconnect();

}  // namespace coop::coast_grab
