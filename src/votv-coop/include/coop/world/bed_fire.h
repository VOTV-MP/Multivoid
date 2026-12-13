// coop/world/bed_fire.h -- a fire a client's cigarette starts in the bed is the host's.
//
// cig_C's first tick, while its player sleeps, wakes the player on a 4% roll and starts a fire_C on the gamemode's bed, its
// fuel 15 and its box the bed's bounds and a margin (cig_C's bytecode). The fire burns the shared world, so it is the host's:
// the host's own cigarette's fire crosses as a world actor (coop/creatures/npc_world_enum, cig_C a source of its catch).
//   - A client's fire is refused at its birth. The world enumerator's spawn catch, which already sees cig_C as a source, hands
//     a client's cigarette fire here; its fire_C::ReceiveBeginPlay, which adds the flammable component and lights it, is
//     cancelled at the script gate, so the copy never burns. The inert actor is ended at the next tick and the host is asked
//     (FireAsk, "my cigarette set my bed alight"), with no place or values: the host reads them itself.
//   - The host judges the ask per sender: alive, rested lately (resting now, or woken in the last few seconds, by the sleep
//     lane's own state changes), the bed nearest its body within reach, and its budget. It builds the fire from that bed as
//     cig_C does (its place, 15 fuel, the bed's bounds and a margin), and it crosses to every peer, the asker included, and to
//     a joiner by the world-actor lane's join.
// If the begin-play watch is not live, a client's fire burns until the next tick, when it is ended and asked. Network logic
// only; the engine through ue_wrap::ground_fire.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct FireAskPayload;
}  // namespace coop::net

namespace coop::bed_fire {

// The begin-play watch and the sleep lane's subscription, and the session. Game thread.
void Install(coop::net::Session* session);

// CLIENT, from the world enumerator's deferred-spawn catch (any thread, before the spawn's finish): a fire_C born of a
// cig_C is this client's cigarette fire. Two name compares, then queued.
void OnClientSpawn(void* src, void* spawned);

// Per pump tick: a client's own fires ended and asked, the host's asks served at their budget. Game thread.
void Tick(coop::net::Session& session);

// HOST: a client's ask, the dispatch's size, slot and reserved checks done. Queued; judged in Tick. Game thread.
void OnAsk(const coop::net::FireAskPayload& p, uint8_t senderSlot);

// [dev] the drill's reads: fires refused at birth and asked (client), asks received, fires started and asks refused (host).
struct DevCounts {
    uint32_t refusedBirth = 0;  // CLIENT: its own fires' begin play cancelled
    uint32_t asked = 0;
    uint32_t kept = 0;          // CLIENT: its own fires kept, on the red
    uint32_t received = 0;
    uint32_t started = 0;
    uint32_t refused = 0;
};
DevCounts DevRead();

void OnDisconnect();

}  // namespace coop::bed_fire
