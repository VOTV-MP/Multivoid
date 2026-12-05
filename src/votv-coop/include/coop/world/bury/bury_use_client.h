// coop/world/bury/bury_use_client.h -- a client's end of its use of a hole. The host's answer to a use names the request: the held item the
// hole's verb took (consumed), which the client destroys through the hand carry, or a refusal, said as the reason's fixed text. Gameplay
// layer (principle 7); game thread.

#pragma once

#include <cstdint>

namespace coop::bury_use_client {

// One admitted BuryAnswer Consumed (CLIENT): counted for now.
void OnConsumed(uint32_t requestId);

// The session's end: says the counts, and forgets them.
void OnDisconnect();

}  // namespace coop::bury_use_client
