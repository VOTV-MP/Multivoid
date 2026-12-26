// coop/dev/rename_drill.h -- [dev] a name changed during a session is every peer's at once.
//   trio -- slots 1 and 2 are in the world before the first change; slot 2 watches.
//   late -- the changes run with slot 1 alone and slot 2, which joins after them, must read the new names.
// The changes: slot 1 takes "Drill One"; the host takes "Drill Host"; slot 1 asks for "Drill Host" too and must get
// "Drill Host2". Every change goes through the `net.nick` row, as the Settings field does. After the second and the third
// each client says what it reads (both rows, its own name, the plate over the other player) and the host compares it with
// its own roster. Every name is put back at the end.
// Lines: "[RENAME-DRILL] ..." and "rig: VERDICT rename PASS|FAIL|INVALID", said by the host.
// Run: --config rename_drill=trio (or late) on every peer. Red, a FAIL: nick_live_off=1 on every peer.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::rename_drill {

// Once per session (the pump's install).
void Install(coop::net::Session* session);

// Game thread, once per pump tick; a single latched read when off.
void Tick();

// Puts this peer's name back if the session ended before the drill did.
void OnDisconnect();

}  // namespace coop::dev::rename_drill
