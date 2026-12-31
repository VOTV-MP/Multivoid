// coop/player/profile_world_saves.h -- what a world save does to the players' profiles, in single player as in a hosted
// session: as the world is gathered into the save object the profiles are set aside as they stand, and when that save is
// written they are cut to disk beside it (coop/player/player_profile_store), so items and world stay one state. A guest's
// process counts no save: its world is a mirror (coop/save/world_lineage). A copy of a save made by the game's save list
// takes the source's set with it.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::profile_world_saves {

// Register the two save seams and hand the session to the lineage. Once at boot, any thread.
void Install(coop::net::Session* session);

// Every tick, menu and world, session or not: the save hook and the watch on the gather until they stand, the store's own
// tick, and what a host has to be told. Game thread.
void Tick();

// How many writes of the live world's save object have been seen and had their profiles cut to disk (the last step of the
// save seam; a write the seam refuses is not counted). A reader waits on the count rising. Game thread.
uint32_t Written();

}  // namespace coop::profile_world_saves
