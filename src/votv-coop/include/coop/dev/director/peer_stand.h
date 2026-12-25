// coop/dev/director/peer_stand.h -- the stage's anchors beside the other players: for each live player this process
// has a body for (the puppets of the registry: the host's on a client, each client's on the host), a point a walker
// may be put at, about 1.75 m from the player, on the side toward the walk's goal. A drill that walks one player to
// another, or to what another stands at, then starts beside it instead of walking the map (stage.h).
//
// The point is never a raw offset. It is proven the way shelter_spot's bed spot and the self-teleport's landing are:
// the NavMesh projection of the ring point (a floor the game lets a walker stand on, so the body is never put inside
// geometry for the out-of-bounds check to hide), on the player's own level, clear of the player's capsule, with the
// capsule's column free of anything solid, and the teleport target the capsule's centre one half-height over that
// floor. Whether the walker can then walk from it to the goal is the stage's route query, the same as for every anchor.
// A player whose pawn is seated (an ATV) counts by its pawn's location: a controller is no test of a player here.
// Dev only; game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::director {

struct PeerStand {
    uint8_t          slot = 0;       // the player's peer slot
    std::string      label;          // "slot 0", or "slot 0 (nickname)", for the stage's log line
    ue_wrap::FVector at{};           // the capsule's centre when the walker stands there
    ue_wrap::FVector player{};       // where the player stands
};

// One stand per live player whose place reads and for which one of the eight ring points, taken toward the goal
// first, passes every test above; a player with no such point is logged with the reason and left out. `from` is the
// walker's place and `goal` the walk's goal: the side toward the goal is the ring's first point, or toward the walker
// when the player stands at the goal itself. `walker` is the local pawn (the trace's and the NavMesh query's context).
std::vector<PeerStand> PeerStands(void* walker, const ue_wrap::FVector& from, const ue_wrap::FVector& goal);

}  // namespace coop::director
