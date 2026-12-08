// coop/creatures/walker_gaze_host.h -- the host combines client visibility levels with its own view.
//
// The host's world.walker_any_gaze picks the rule. On (the default): any player's gaze freezes a walker. Off: only the gaze of
// the player it hunts does, as before this lane took every viewer (a client target's level answers the walker's gaze reads,
// the host's camera included; a host target leaves them to the game). Every client's level is kept either way, so a change of
// the row applies at the next gaze read.
// TRUST: a client's level is taken as its pose is: the host cannot render a client's view. A false level freezes or releases
// only walkers within kWalkerGazeReachCm of that client's puppet.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WalkerSeenPayload;
}  // namespace coop::net

namespace coop::walker_gaze_host {

// Subscribe to walker lifetime and player life events. Game thread.
void Install(coop::net::Session& session);

// Validate and apply one client's level for an active walker. Game thread.
void OnSeen(const coop::net::WalkerSeenPayload& p, uint8_t senderSlot);

// The mannequin drill's read of a client's admitted level. Game thread.
bool SeenBy(void* walker, uint8_t slot);
uint32_t GazeReads(void* walker);

// Clear the departing client's level from every active walker. Game thread.
void OnPeerLeft(uint8_t slot);

// Clear all levels and disarm the gaze hooks. Game thread.
void OnDisconnect();

}  // namespace coop::walker_gaze_host
