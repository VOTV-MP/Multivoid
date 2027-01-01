// coop/building/building_lifecycle.h -- the building lane's install, per-tick carrier and ends. The lane is the nail, wall,
// unfinished wall, poster and rug pieces (coop/element/building.h), given Building rows on the host (building_enrol) and
// adopted by a joiner (building_adopt). A row ends with its actor (the death seam announces it) and with its world (a
// level transition is not announced, so the lane listens for the world's change) and its session; a row's end never
// destroys an actor, since the piece is the game's and a joiner's copy is its own. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::building_lifecycle {

// Keep the session (building_session), listen for the world's change and for the end of a piece's actor. Called once when the subsystems
// are wired; idempotent.
void Install(coop::net::Session* session);

// Per pump tick, the lane's one call from the pump: the lane's watches on the Blueprint bodies of walls, posters, rugs and nails
// are registered and settled, its client side is retried, and a joiner's waiting pieces are asked again (building_adopt::Tick).
// A latched read once settled.
void Tick();

// The session ended: every row goes, the actors stay.
void OnSessionEnd();

}  // namespace coop::building_lifecycle
