// coop/world/cave_rock_sync.h -- the rock at the Antibreather's cave is the host's.
//
// antibreatherSPawner_C's `block` opens the cave while its creature lives and shuts it once the creature is gone and
// player 0 is far; each copy ran it on its own creature and player, so a cave stood open for one and shut for another.
// HOST: its reads of "the player" answer the player nearest it, and what the block leaves is sent when it differs from
// what was last sent, and to a joiner. CLIENT: once the host's word has come, its own block is refused and the word put
// on its own rock; a "shut" waits while this guest's own player stands in the mouth of the cave. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::cave_rock_sync {

inline constexpr uint32_t kCueCaveRock = 214;  // the cave; x 1 open or 0 shut, y the spawner's canPlay

// Store the session and register the watch, once. Called every pump tick. Game thread.
void Install(coop::net::Session* session);

// HOST: once a world has settled, the spawner serves the nearest player. Game thread.
void Tick();

// CLIENT: an EventCue; true when it was this lane's. Game thread.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: a client's world is ready: the spawner serves the nearest player again, and the cave as it stands is told to
// that client. Game thread.
void OnPeerWorldReady(int slot);

void OnDisconnect();

// [dev] A drill's hold on the send: while held the host sends nothing of the cave. Cleared at a session's end.
void DevHold(bool held);

// [dev] How many times the host's block has run with a guest connected, held or not. Game thread.
uint32_t DevFired();

// [dev] What a client did this session, for the drills. Game thread.
struct Counts {
    uint32_t refused = 0;  // its own blocks refused once the host's word had come
    uint32_t applied = 0;  // times the host's word was put on its rock
    uint32_t waited = 0;   // times a "shut" waited for this guest to leave the cave's mouth
};
Counts GetCounts();

}  // namespace coop::cave_rock_sync
