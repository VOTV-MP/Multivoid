// coop/creatures/erie_sync.h -- the living Erie on the world-actor lane.
//
// The living Erie (eriePlushLive_C, and its evil and good forms) is the host's: a client's copy is a world-actor mirror.
// Its births follow the one birth rule (coop/world/shared_births), and its bodies that do more than bear are refused on a
// client (coop/world/spawn_authority). What a client player's act on its copy does is coop/props/prop_act_erie's.
// Join: the host enrols what of the family stands (the living Eries, their drags, a chop, a rise) on the world-actor
// lane once the session's world has settled, and the join snapshot carries it; the game saves all but the chop, so a save
// load makes them on every machine, and a joiner retires its own save's twins at the snapshot's end.

#pragma once

namespace coop::net { class Session; }

namespace coop::erie_sync {

// Remembers the session.
void Install(coop::net::Session* session);

// HOST: what of the family stands is enrolled, once a session. Game thread, once a tick.
void Tick();

// CLIENT: the join snapshot ended (event_feed's SnapshotComplete): this joiner's own save-loaded twins are retired.
void OnJoinSnapshotComplete();

void OnDisconnect();

namespace dev {   // called only from src/coop/dev/ (the Erie drill)

// HOST: the walk is owed again, for an Erie laid after it ran; and whether it has run. Game thread.
void WalkAgain();
bool Walked();

}  // namespace dev

}  // namespace coop::erie_sync
