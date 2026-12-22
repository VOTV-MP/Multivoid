// coop/world/arir_ship_sync.h -- the Ariral ship story event's arrival cue on every player's machine. The host watches
// arirShipAppear_C::runTrigger and sends EventCue 162; each client replays it on its own level-placed trigger, and its
// own un-replayed run is refused. The ship itself (arirShip_C) crosses on the world-actor lane.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::arir_ship_sync {

inline constexpr uint32_t kCueArirShipAppear = 162;  // x, y, z of arirShipAppear_C::runTrigger

void Install(coop::net::Session* session);
bool OnCue(const coop::net::EventCuePayload& p);
void OnDisconnect();

}  // namespace coop::arir_ship_sync
