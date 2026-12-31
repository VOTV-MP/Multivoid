// coop/props/garbage_gun_sync.h -- a client's garbage gun fires for every player: the host makes the clump.
//
// The gun's left use (prop_garbageGun_C::playerHandUse_LMB) spawns a garbage clump at its holder's camera and throws it
// along the camera's forward. A clump made by a client's game would be that machine's alone, so a client's own birth is
// refused while its gun's use runs, as a spawner's roll is (coop/world/spawner_roll_intent): the gun's sound still plays.
// The camera's place and forward are asked of the host (GarbageShot), which judges the ask and makes the clump as the
// gun does; the clump, and the chip pile it lands as, cross as any host birth does. The host's own shot, and a host with
// no clients, are the game's. MTA refuses a client's own explosion, the client asks, and the server judges it and tells
// every player (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2831-2950). Late join: nothing to replay,
// the clumps are in the host's world. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct GarbageShotPayload;
}  // namespace coop::net

namespace coop::garbage_gun_sync {

// Watch the gun's left use and keep the session. Idempotent.
void Install(coop::net::Session* session);

// HOST: a client's shot, its sender, length and numbers checked by the dispatch; queued for the judge.
void OnAsk(const coop::net::GarbageShotPayload& p, uint8_t senderSlot);

// HOST: judges the queued shots, one head a sender a tick at its budget.
void Tick(coop::net::Session& session);

// What this peer did, for the drill: the shots it asked of the host; on the host, the clumps made and the asks refused.
struct Counts {
    uint32_t asked = 0, made = 0, refused = 0;
};
Counts GetCounts();

// Session teardown.
void OnDisconnect();

}  // namespace coop::garbage_gun_sync
