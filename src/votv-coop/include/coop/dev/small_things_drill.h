// coop/dev/small_things_drill.h -- shared things, each by the game's own verb, compared on both peers.
//
// small_things_drill=<stage>|all on BOTH peers. A stage is one or more parts: the host stands what a part needs by slot 1's
// body and names it in the lobby chat, one side acts by the game's own function, then slot 1 says its world's line, hashed, once
// every second and a half and the host compares it with its own. A part holds when two reads in a row agree and neither side
// misses what the act should have left. The host says `rig: VERDICT small-<stage> PASS|FAIL|INVALID` for each stage, and for
// `all` `small-all` at the end; what could not be set up is INVALID, never PASS. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::small_things_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::small_things_drill
