// coop/world/dreambase_sync.h -- dreamer_dreambase_C save-actor presence on every peer.
//
// dreamer_dreambase_C derives from actor_save_C with no functions or tick. Because runEvent("dreambase")
// is host-only (kNoReplayRows), clients never received the marker actor.
//   HOST   -- polls live dreamer_dreambase_C actors and sends EventCue 151 (location); SendJoin replays
//             them to late joiners.
//   CLIENT -- spawns a mirror dreamer_dreambase_C at the host's location unless one is already nearby.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::dreambase_sync {

inline constexpr uint32_t kCueDreambaseAt = 151;  // x, y, z = world location

void Install(coop::net::Session* session);
void Tick();
bool OnCue(const coop::net::EventCuePayload& p);
void SendJoin(int slot);
void OnDisconnect();

}  // namespace coop::dreambase_sync
