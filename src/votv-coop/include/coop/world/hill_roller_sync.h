// coop/world/hill_roller_sync.h -- the hill roller's rumble is heard by every player.
//
// The hillRoller prank places a hillRollerSpawner_C on the host. A player at its box sets it off: its Spawn makes the props
// that roll down the hill, which the prop lane carries, and its audio component rumbles, which nothing carried.
//   HOST   -- a Spawn that ran is sent to every client (EventCue 173, the spawner's place).
//   CLIENT -- plays the class's own rumble there, by its falloff. It has no spawner. A joiner is sent none: one sound.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::hill_roller_sync {

// The EventCue id; the cue registry's ids are append-only.
inline constexpr uint32_t kCueHillRumble = 173;   // the host's hill roller was set off, at x, y, z

void Install(coop::net::Session* session);

// A client's receiver: true when the cue was this lane's. Game thread.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

// CLIENT: the rumbles played this session, for the drill. Game thread.
uint32_t Played();

}  // namespace coop::hill_roller_sync
