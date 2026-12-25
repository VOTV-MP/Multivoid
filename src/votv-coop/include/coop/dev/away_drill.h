// coop/dev/away_drill.h -- [dev] the away mark's drill (ini away_drill=on on both peers; VOTVCOOP_AWAY_DRILL), two players on
// one launch, both game windows behind other windows.
//
// Each peer reads coop/player/away_state right after its tick, with that tick's clock. The guest drives its own state by a
// posted Escape, a minimised window and the dev seams that stand in for what Windows answers, and says each state to the host
// as a drill marker; the host, stood beside it (coop/dev/nameplate_stage), reads the mark on the guest's plate after fresh
// poses, and the guest reads the host's once (a peer that was away before this one joined). Three reds run in the same launch,
// each the same reading made to be refused. Every drill line begins `away_drill: ` and the run ends on
// `rig: VERDICT away PASS|FAIL|INVALID -- <why>`: the host says PASS, either peer FAIL or INVALID, and every ending puts the
// seams and the window back. A game window found in front in a step that asks Windows, a peer whose plate style shows no
// mark, and a session that ends under the drill are INVALID, never FAIL.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::away_drill {

// Per frame. A latched read when the row is off. Game thread.
void Tick(coop::net::Session* session);

// The session's end, from the dev lanes' teardown. Game thread.
void OnDisconnect();

}  // namespace coop::dev::away_drill
