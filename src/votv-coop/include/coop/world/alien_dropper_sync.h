// coop/world/alien_dropper_sync.h -- the Halloween horde's saucer is one saucer, the host's, and helps every player.
//
// The horde's alien summoner lands and mints a ufoAlienDropper_C (ReceiveBeginPlay: a hint, the descent, a hint and the
// pyramid's trigger 30 s later, and 30 s after that a hint, the base's blackout, a power effect on the player and a heal of 5
// health every 0.1 s). It drops alien zombies, and rises when they are spent. All of it is player 0's, the host's.
//   HOST: its dropper is a world actor (coop/world/world_actor_sync). Each step its graph takes is told to every client once
//   the dropper has an id (kCueDropper, x = Step, y = that id), and a joiner is told the steps that still stand.
//   CLIENT: it bears no dropper of its own, a save's included (coop/world/shared_births), and a copy begins no graph, so it
//   says, arms and drops nothing. At the host's step the copy runs the same step for this machine's player.
// Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::alien_dropper_sync {

inline constexpr uint32_t kCueDropper = 181;  // x = Step, y = the dropper's world-actor id

enum class Step : uint8_t {
    Sighted = 1,  // its first hint
    Down,         // the descent
    Coming,       // its second hint
    Power,        // its third hint, the power and the heal
    Cured,        // its 10 s timer took this player's bleeding
    Up,           // the effect off, and it rises
    Count
};

// The watches, once per process; called every pump tick.
void Install(coop::net::Session* session);

// Every pump tick with the world up: a loaded save's dropper enrolled on the host, the steps due told, and a client's
// waiting steps applied.
void Tick();

// HOST: the steps that still stand, to a joiner, behind the world actors' snapshot.
void QueueConnectBroadcastForSlot(int slot);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// CLIENT, at the announce of its world: the steps waiting for a copy of the world left go. The joiner's broadcast tells
// what stands again.
void OnClientWorldReady();

// On LastPeerLeft the waiting steps go and the host's record of a standing saucer stays.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::alien_dropper_sync
