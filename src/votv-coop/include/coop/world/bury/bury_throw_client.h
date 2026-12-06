// coop/world/bury/bury_throw_client.h -- a client's shovel throw is an ask of the host. The game throws the dirt a shovel holds from the
// swing's notify, by calling mainPlayer_C::throwShovelItem(NewVel), a Blueprint function body (mainPlayer.cpp:2380, :17024): it spawns a
// prop_dirtball_C at the shovel component's world transform and sets the ball's velocity, and the caller then empties the component
// (:2385). A ball born in a client's own game would be an actor the host never made, so the lane cancels the call on the local player
// whose world is announced (a script-gate PRE on the body, watched by name) and sends BuryAsk Throw: the component's world transform and
// NewVel, as the game computed them. The game's own caller empties the client's shovel after the cancelled call, so it shows empty
// whatever the host answers. A shovel that holds no dirt is left alone: the body does nothing then.
// The host's refusal comes back as BuryAnswer, and the client says the reason's fixed text on its own HUD. Gameplay layer (principle 7);
// game thread.

#pragma once

#include "coop/world/bury/bury_wire.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_throw_client {

// Stores the session pointer and, on a client, registers the watch (it goes live once the game thread resolves its name); on a host it
// is retired if an earlier client session left it. Idempotent: the pump calls it every tick.
void Install(coop::net::Session* session);

// Every net-pump tick: says once whether the watch is live or dead for good.
void Tick();

// One admitted BuryAnswer Refused (CLIENT): true when it names a throw of this client's (its reason is shown), false for an id that is
// not, which the other lanes then look up.
bool OnRefused(const coop::bury_wire::Answer& answer);

// The session's end: says the counts, and forgets them and the open requests.
void OnDisconnect();

// DEV-DRILL ONLY (the bury drill's throw_measure arm, coop/dev/bury_drill_throw), game thread: a hook told of each throw the PRE took, right
// after the send, with the request id (0 when the red held the ask back, the link refused it or the throw did not read), the shovel
// component's place and NewVel; and a hook told of each admitted refusal of a throw of this client's.
using ThrowHook = void (*)(uint32_t requestId, const float (&place)[3], const float (&vel)[3]);
void SetThrowHook(ThrowHook hook);
using AnswerHook = void (*)(uint32_t requestId, uint8_t reason);
void SetAnswerHook(AnswerHook hook);

}  // namespace coop::bury_throw_client
