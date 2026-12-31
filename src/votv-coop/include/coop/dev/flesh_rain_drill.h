// coop/dev/flesh_rain_drill.h -- the host's flesh rain falls on every player (coop/world/flesh_rain_sync).
// flesh_rain_drill=run on every peer, three players, slot 2 joining last, a fresh game: the host sends slot 1 400 m off,
// begins a rain as the day cycle does and goes to the base's bed. Every guest's rain must be left out of the save and the
// host's own kept, by the game's ignoreSave. Slot 1 must have the intro and clumps within 150 m of it, and a rain its own game
// begins must end at once; slot 2, joining during the rain far from the host, must have both about it. Then slot 1 leaves,
// slot 2 after it, and the rains left must be the host's own alone. The host says `rig: VERDICT flesh_rain
// PASS|FAIL|INVALID` at the first failed reading; a bound only INVALID. Reds flesh_rain_off, flesh_rain_red. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::flesh_rain_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::flesh_rain_drill
