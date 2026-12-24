// coop/dev/hound_drill.h -- a fossilhound's dig-out and hit sound reach every player (coop/creatures/hound_sync).
// hound_drill=run|join on BOTH peers. run: the host spawns a hound 10 m beside slot 1 and 25 m up, waits for its dig-out, then
// calls its addDamage three times, 500 ms apart; slot 1 says whether its copy was hidden before the host's word, shows
// after it, and how many hit sounds it played. join: the host's hound is out of the ground before slot 1's world is
// ready, and slot 1's copy must show. The host says `rig: VERDICT hound PASS|FAIL|INVALID`; a bound says INVALID only.
// Reds: hound_sync_off (run), hound_join_off (join). Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::hound_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::hound_drill
