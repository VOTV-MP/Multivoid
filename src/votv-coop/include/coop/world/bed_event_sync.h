// coop/world/bed_event_sync.h -- trigger_bedEvent_C / bedEvent_C presence and wake cleanup on every peer.
//
// trigger_bedEvent_C::runTrigger spawns bedEvent_C, which moves the bed prop (prop lane) and listens
// for mainPlayer_C::wokenUp to teleport player 0 and destroy itself.
//   HOST   -- watches trigger_bedEvent_C::runTrigger (EventCue 156) and bedEvent_C::woken
//             (EventCue 157). SendJoin replays a live bedEvent_C.
//   CLIENT -- refuses runTrigger and the copy's woken; spawns bedEvent_C on 156 (matching event presence
//             without forcing an unexpected teleport on a non-sleeping client) and destroys it on 157.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::bed_event_sync {

inline constexpr uint32_t kCueBedEventAt    = 156;  // x, y, z = bedEvent_C location
inline constexpr uint32_t kCueBedEventWoken = 157;  // host bedEvent_C ended via woken()

void Install(coop::net::Session* session);
void Tick();
bool OnCue(const coop::net::EventCuePayload& p);
void SendJoin(int slot);
void OnDisconnect();

}  // namespace coop::bed_event_sync
