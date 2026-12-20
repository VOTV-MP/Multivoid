// coop/dev/possessor_drill.h -- a client's kerfus possessor digs and possesses nothing (coop/world/spawn_authority's
// kerfusPossessor_C rows). possessor_drill=run on BOTH peers: slot 1 runs its own copy's manualSpawnMurderfur and
// possssss, the calls the possessor's timer and the console make; both must be refused and no murderfur dig may stand on
// slot 1. The host says `rig: VERDICT possessor PASS|FAIL|INVALID`; a bound only INVALID. Red possessor_rows_off on both:
// the rows are left out, so slot 1's own calls run (FAIL). Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::possessor_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::possessor_drill
