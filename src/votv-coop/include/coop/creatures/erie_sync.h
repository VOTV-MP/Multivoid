// coop/creatures/erie_sync.h -- the Erie family's world actors: a drag, a chop, a rise.
//
// The living Erie (eriePlushLive_C, and its evil and good forms) is a creature of the host's (coop/creatures/npc_sync).
// The births of its family follow the one birth rule (coop/world/shared_births), and its bodies that do more than bear are
// refused on a client (coop/world/spawn_authority). What a client player's act on an Erie's copy does is
// coop/props/prop_act_erie's, and the drag a client player carries is coop/creatures/erie_carry's.
// Join: the host enrols what of the family's world actors stands on the world-actor lane once the session's world has
// settled, and the join snapshot carries it. The game saves all but the chop, and a guest's own save load of the others is
// refused (shared_births' table of what the host's snapshot brings), so a joiner holds the host's alone.

#pragma once

namespace coop::net { class Session; }

namespace coop::erie_sync {

// Remembers the session.
void Install(coop::net::Session* session);

// HOST: what of the family stands is enrolled, once a session. Game thread, once a tick.
void Tick();

void OnDisconnect();

}  // namespace coop::erie_sync
