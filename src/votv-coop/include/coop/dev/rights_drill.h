// coop/dev/rights_drill.h -- [dev] who may use the Sandbox menu and the cheat tools, judged on two peers
// (rights_drill=sandbox|story; a no-op unless set). The host puts the setting and its entry about the client in force
// and says each step; the client presses the game's own keys, clicks the menu, uses a toolgun and sends a raw request,
// and judges what came of it. A first failure ends the run.
//
// sandbox (the host's world in Sandbox: a fresh one under new_game_mode=sandbox): the three cancels of a denied player,
// said on their own line as the first step; by default the key opens the menu and a click is born on both peers; an open
// menu closes when the host denies; a denied click makes nothing; allowed by name while the setting is no, the menu
// opens and the cheat menu stays shut; the host's own cheat menu; by default a raw cheat request is refused; a zombie in
// the game's own menu is refused with its line and a cube is the client's own birth, and with the right the zombie is
// asked of the host and born there once.
// story (a new game): the key opens nothing and a raw request is refused; with the setting yes the request runs.
//
// The red arm is the dev row sandbox_gate_break, which leaves one cancel out: the step that judges it must FAIL.
// Lines tagged [RIGHTS-DRILL]; the host says `rig: VERDICT rights PASS|FAIL|INVALID` at every ending, a client's
// failure included, after it has taken back its permission entry about that client.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::rights_drill {

void Tick(coop::net::Session* session);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::rights_drill
