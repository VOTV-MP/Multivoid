// coop/dev/goose_drill.h -- [dev] a guest breaks a goose plush (row goose_drill, both peers): the host, gone to the KPP
// gate, bears the Rufus and the guest sees them (coop/props/container_break, coop/creatures/npc_sync), then three beside
// the guest grab the guest and hurt it, and not the host (coop/creatures/rufus_hunt). Each step and verdict waits on an
// event (a peer's word behind the lane's own messages, the hunt's count of polls and hurts); a bound says INVALID only.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::goose_drill {

// Advance this peer's step. Every pump tick; a latched read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the guard is put back and the steps start over.
void OnDisconnect();

}  // namespace coop::dev::goose_drill
