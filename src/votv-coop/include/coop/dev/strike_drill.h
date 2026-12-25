// coop/dev/strike_drill.h -- [dev] a lightning strike is one for every player (strike_drill=on, both peers, one client).
//
// The host forces rain and bears three lightning analyzers through the game's own classes: on sand, 5 m from the
// client's puppet and 5 m from itself. For each, the client must get one strike where the host's came down, with no
// explosion of its own dissolved and no crystal born, after hearing five or more sparks; the host's word behind each
// mark fences it, so a strike that has not run by then fails. The near one, judged at its copy's end, must hurt the
// client by one damage call of the host's explosion. Then the client's own church roll must be refused, and the host's
// must pick both players and reach the client's puppet. Each step ends on a drill marker; a time bound only says
// INVALID. The peer that reaches the verdict says "rig: VERDICT strike". The red arms are the strike_red row's.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::strike_drill {

// Store the session and, with the drill on, open the marker door and watch the strike's begin play. Game thread.
void Install(coop::net::Session* session);

// One step of this peer's side; one config read when the drill is off. Game thread.
void Tick();

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::strike_drill
