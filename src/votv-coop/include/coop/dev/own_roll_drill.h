// coop/dev/own_roll_drill.h -- what each world once rolled for itself is the host's alone (coop/world/greenfire_sync,
// coop/world/spawn_authority, coop/creatures/npc_mirror_families).
// own_roll_drill=run on BOTH peers: each bears a green fire in front of its player, and slot 1 one shrimpEaterMaster_C, which
// it asks to eat. The host then bears tomtenisse_C and touches its fire with the extinguisher 240 times. Slot 1 reads: its
// fire gone, the host's stone and no second one, the creature's copy here, and the refusal counted. The host says
// `rig: VERDICT ownroll PASS|FAIL|INVALID`; a bound only says INVALID. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::own_roll_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::own_roll_drill
