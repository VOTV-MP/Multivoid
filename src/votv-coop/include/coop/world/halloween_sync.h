// coop/world/halloween_sync.h -- one count of Halloween pumpkins for every player.
//
// Each machine's halloweenMaster counts its own player's takes. The pumpkins are the host's (the world-actor lane carries
// them, and coop/props/prop_act_halloween asks a guest's take of the host), so the count is the host's. After its master's
// addPumpkin the host sends the count "said", and each guest writes one less and runs its own addPumpkin, which hints and
// laughs. After its check (a spooky pumpkin writes the count itself), and to a joiner, the count goes "quiet" and is only
// written. The horde the thirteenth bears is the host's (coop/world/shared_births). Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::halloween_sync {

inline constexpr uint32_t kCuePumpkins = 199;  // x the count of pumpkins, y 1 when it is said and 0 when it is quiet

// Store the session and register the watches, once. Called every pump tick. Game thread.
void Install(coop::net::Session* session);

// CLIENT: an EventCue; true when it was this lane's. Game thread.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: a client's world is ready: the count as it stands is told to it, quietly. Game thread.
void OnPeerWorldReady(int slot);

void OnDisconnect();

// [dev] A drill's hold on the send: while held the host sends nothing of the count. Cleared at a session's end.
void DevHold(bool held);

// [dev] How many times the host's count has changed with a guest connected, held or not. Game thread.
uint32_t DevFired();

// [dev] What a client wrote this session, for the drills. Game thread.
struct Counts {
    uint32_t said = 0;   // counts it ran its own addPumpkin for
    uint32_t quiet = 0;  // counts it only wrote
};
Counts GetCounts();

}  // namespace coop::halloween_sync
