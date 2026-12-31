// coop/world/greenfire_sync.h -- the green fire is put out for every player at once.
//
// The midnight fire (greenfire_C, from its greenFireSpawner_C) counts 240 touches of an extinguisher's ray and ends in blasts
// and a stone. Every peer's level makes its own copy, and each counted only its own rays, so one player put the fire out and
// it burned on for the rest, and each peer that ended it bore a stone of its own. Now the count is the host's, whose rays
// include every client's spray (coop/props/fireext_sync casts them from the puppets):
//   HOST   -- after a touch of its fire, sends EventCue 711 with the touches left, one in eight and at the end.
//   CLIENT -- its own ray's touch is refused. The host's count is written into its copy and one touch is run on it, which
//             shrinks the flame and, at the end, plays the ending's roars; the ending's blasts and stone are refused
//             (coop/world/shared_births) and the host's cross. With no copy here at the end, the spawner alone goes.
// A joiner sees a fire partly put out at its full size until the next touch. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::greenfire_sync {

inline constexpr uint32_t kCueGreenfire = 711;  // x = the touches the host's fire has left

void Install(coop::net::Session* session);

// Registers the watch until the gate takes it.
void Tick();

bool OnCue(const coop::net::EventCuePayload& p);  // CLIENT: true when the cue was this lane's

void OnDisconnect();

}  // namespace coop::greenfire_sync
