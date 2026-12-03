// coop/props/flame_sync.h -- a flamethrower's flame is seen and heard by every player, and its fires are the host's.
//
// A flamethrower (prop_flamethrower_C) held with the left button down shows its flame and sound and ticks fireRay: a
// sphere cast along the flame that ignites everything near its hit. Each ran on the holder's machine alone, and a
// client's ignites were refused by the fire lane (coop/props/prop_fire_sync), so a client's flamethrower showed and
// burnt nothing for anyone else and lit nothing at all. Now:
//   HOLDER -- its flame's start and end go out (FlameState): a client's to the host, which passes it on.
//   OTHERS -- show the flame and its sound on their copy of the holder's hand item.
//   HOST   -- casts fireRay from its copy of a client's flamethrower each tick the flame is on, and its own as the
//             game does, so its fires, which the fire lane carries, are the only ones; any other fireRay is refused.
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
