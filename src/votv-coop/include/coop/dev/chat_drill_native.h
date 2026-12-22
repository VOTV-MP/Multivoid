// coop/dev/chat_drill_native.h -- [dev] the chat drill's native arm (ini chat_drill=native, the host and client 1): the chat in
// the game's own widgets played as a player plays it, with posted keys and a posted pointer, judged from what the widgets and the
// store hold. The host runs the legs in order (look, keys, escape, focus, scroll, ttl, spread, cost, evict, yield) and then each
// red arm in the same launch; client 1 checks its join seed and its missing microphone, and after the host's last leg its bar's
// release and its leave with the bar open. Each leg says its name with PASS, FAIL or INVALID, and the run ends on the first FAIL
// or INVALID; the run's one passing verdict, under the tag chat_native, is client 1's, said after its last step.
// The rows the run needs: on both peers chat_drill=native and drill_cursor=1; on client 1 also voice.enabled=1 and
// voice_nomic_drill=1, which client 1 checks before it says its world is ready.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chat_drill_native {

// Which production site a red arm switches off, live.
enum class Fix { NavKeys, Yields, Spread, TtlCall, Heights };

// True while the drill's red arm has `fix` switched off; false at every other time. Any thread.
bool Disabled(Fix fix);

// Every pump tick while chat_drill reads "native": starts the drill's thread once its peer is ready. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the next one starts the drill over.
void OnDisconnect();

}  // namespace coop::dev::chat_drill_native
