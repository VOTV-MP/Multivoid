// coop/element/world_end.h -- the element table lets a world's local prop rows go when that world ends.
//
// A local row names an actor of one world, and an id stands for as long as its row does. A process that leaves a
// world while the table still holds that world's rows refuses the ids of its next session: a host's own ids collide
// with them, and so does a guest's mirror of a new host's row. So the rows are retired at the change of world itself, on
// either role and with no session, and parked in ElementDeleter: their ids stay taken until the next session's tick
// frees them, ahead of its first message. Mirrors are the session's and are not touched here; a grime decal's row goes
// the same way, in coop/interactables/grime_decal_host, which owns those elements.
//
// MTA frees an element's id in the element's own destructor (reference/mtasa-blue/Server/mods/deathmatch/logic/
// CElement.cpp:130, CElementIDs.cpp:36 PushUniqueID). Divergence: here a world takes all its actors with it and no lane
// hears an end for them, so the change of world is the edge. Game thread.

#pragma once

namespace coop::element::world_end {

// Registers the world-change listener. Idempotent. Game thread.
void Install();

}  // namespace coop::element::world_end
