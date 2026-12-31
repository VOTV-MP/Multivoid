// coop/player/profile_world_saves.h -- what a world save does to the players' profiles, for the host and its guests:
// as the world is gathered into the save object the profiles are set aside as they stand, and when that save is
// written they are cut to disk beside it (coop/player/player_profile_store), so items and world stay one state.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::profile_world_saves {

// Cache the session pointer and register the two save seams. Called at every session start.
void Install(coop::net::Session* session);

// Per tick: the host's watch on the gather, tried at 1 Hz until it stands. Game thread.
void Tick();

// HOST: how many writes of the hosted world's save object have been seen and had their profiles cut to disk (the
// last step of the save seam; a write the seam refuses is not counted). A reader waits on the count rising. Game thread.
uint32_t Written();

}  // namespace coop::profile_world_saves
