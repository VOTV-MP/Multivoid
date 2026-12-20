// coop/world/arir_ship_sync.h -- the Ariral ship story event (arirShip_C and arirShipAppear_C) on
// every player's machine. The host watches arirShip_C::ReceiveBeginPlay and arirShipAppear_C::runTrigger
// and sends EventCue 142-144; each client spawns its own arirShip_C at the host's transform and
// replays arirShipAppear_C::runTrigger so every peer sees the flyby, scanline, particles and sound.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::arir_ship_sync {

inline constexpr uint32_t kCueArirShipRot    = 142;  // pitch, yaw, roll of arirShip_C, sent before spawn
inline constexpr uint32_t kCueArirShipSpawn  = 143;  // x, y, z of arirShip_C
inline constexpr uint32_t kCueArirShipAppear = 144;  // x, y, z of arirShipAppear_C::runTrigger

void Install(coop::net::Session* session);
void SendJoin(int slot);
bool OnCue(const coop::net::EventCuePayload& p);
void OnDisconnect();

}  // namespace coop::arir_ship_sync
