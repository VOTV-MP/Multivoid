// coop/dev/flesh_rain_drill.h -- the host's flesh rain falls on every player (coop/world/flesh_rain_sync).
// Set on every peer of a fresh game: the guests stand at the KPP gate, the host goes to the base's bed and, once they are beyond
// a rain's reach, begins a rain as the day cycle does. The guest's rain is left out of the save, the host's kept (ignoreSave).
// flesh_rain_drill=run, one guest, which the rig kills and starts again (--rejoin): 60 clumps into its rain it has 10 or more
// within reach, one intro and no rain of its own; a rain its own game begins ends at once; with it gone the host's own rain
// alone is left and alone holds its event; a tick after its first pose on its return a rain for it lives, read the same way.
// flesh_rain_drill=share, two guests: the second, under the first's rain, gets none; the first leaves, and a tick later a rain
// for the second lives, read the same way. The host says `rig: VERDICT flesh_rain PASS|FAIL|INVALID` at the first failed
// reading; a bound says INVALID only. Reds flesh_rain_off, flesh_rain_red. The rig's marks: HOST HOLDS LIFE 1, HOST ALONE
// JUDGED. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::flesh_rain_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::flesh_rain_drill
