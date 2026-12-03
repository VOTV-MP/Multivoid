// coop/props/flame_sync.h -- a flamethrower's flame is seen and heard by every player.
//
// A flamethrower (prop_flamethrower_C) held with the left button down shows its flame and sound and ticks fireRay: a
// sphere cast along the flame that ignites everything near its hit. The flame and sound showed on the holder's machine
// alone. Its fires are the fire lane's: a client's ignites are asked of the host (coop/props/prop_act_fire_ask). Now:
//   HOLDER -- its flame's start and end go out (FlameState): a client's to the host, which passes it on. Its own
//             fireRay runs, as the game ticks it.
//   OTHERS -- show the flame and its sound on their copy of the holder's hand item, whose fireRay is refused, so the
//             host's copy of a client's flamethrower lights nothing beside that client's asks.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct FlameStatePayload;
struct CrankCuePayload;
}  // namespace coop::net

namespace coop::flame_sync {

void Install(coop::net::Session* session);
void Tick();

void OnState(int senderSlot, const coop::net::FlameStatePayload& p);

// A crank flashlight's crank: the host shows a client's on its copy of that hand and passes it on; a client shows the
// host's word of another player's.
void OnCrank(int senderSlot, const coop::net::CrankCuePayload& p);

void OnDisconnect();

}  // namespace coop::flame_sync
