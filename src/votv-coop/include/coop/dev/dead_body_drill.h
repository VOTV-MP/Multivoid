// coop/dev/dead_body_drill.h -- [dev] a player who dies falls on every other screen and stands again once it wakes.
//   SLOT 1 -- once the revive can answer a death (world settled, the arm ready, the spawn protection over) and
//             dead_body_viewers other players are in: takes the game's own lethal hit, once.
//   EVERY OTHER PEER -- reads the head of slot 1's body as it is shown here: 4 s into the death it must lie under the
//             height the body's middle stood at, with the fall shown; 3 s after the revive it must stand over it again.
// The host says "rig: VERDICT deadbody"; a client that watches says FAIL or its own reading. A death or a revive that
// never comes is INVALID. Red: dead_body_off (the dying peer).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::dead_body_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::dead_body_drill
