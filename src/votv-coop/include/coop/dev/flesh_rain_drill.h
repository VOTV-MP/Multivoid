// coop/dev/flesh_rain_drill.h -- the host's flesh rain falls on every player (coop/world/flesh_rain_sync).
// flesh_rain_drill=run on every peer, slot 2 joining last: the host sends slot 1 400 m off and begins a rain as the day cycle
// does. Slot 1 must have the intro and clumps within 150 m of it, and a rain its own game begins must end at once; slot 2,
// joining beside the host during the rain, must have the intro and clumps about it. The host says `rig: VERDICT flesh_rain
// PASS|FAIL|INVALID`; a bound only INVALID. Red flesh_rain_off. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::flesh_rain_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::flesh_rain_drill
