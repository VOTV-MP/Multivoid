// coop/dev/break_blast_drill.h -- [dev] a guest breaks props whose break is a blast (row break_blast_drill, both peers):
// the host must make each blast, once, and the guest must see it (coop/props/container_break), one of them a gas can the
// guest took 15 m from itself under a push's row. A break the host refuses is a FAIL; a bound says INVALID only.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::break_blast_drill {

// Advance this peer's step. Every pump tick; a latched read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the guard is put back and the legs start over.
void OnDisconnect();

}  // namespace coop::dev::break_blast_drill
