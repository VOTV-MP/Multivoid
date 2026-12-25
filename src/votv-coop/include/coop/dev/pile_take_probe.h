// coop/dev/pile_take_probe.h -- [dev] a probe that prints what a take from a trash pile does on a guest (`[dev]
// pile_take_probe=host` on the host, `=guest` on the client; VOTVCOOP_PILE_TAKE_PROBE).
//
// The guest runs the game's own verbs on piles of its world, leg by leg: a take by hand, one by the vacuum, takes until a
// pile ends, a take from a pile written empty, and a pick-up of a brick the host spawned; then two times. The host prints
// the pile states, pile ends, destroys and prop births that reach it. Every line begins `pile_take: ` and states what was
// read. `rig: VERDICT pile_take PASS` says every leg has printed its facts; INVALID names the leg and what was missing.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct PropSpawnPayload;
struct PropDestroyPayload;
struct TrashPileStatePayload;
}  // namespace coop::net

namespace coop::dev::pile_take_probe {

// Per frame. A latched read when the row is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: both halves start over; the guest keeps the piles it used, so a rejoin takes others.
void OnDisconnect();

// What reached this peer, told from the dispatch. Each is a latched read when the row is off. Game thread.
void NoteWireSpawn(const coop::net::PropSpawnPayload& p, int senderSlot);   // after the spawn was applied
void NoteWireDestroy(const coop::net::PropDestroyPayload& p, int senderSlot);
void NoteWirePileState(const coop::net::TrashPileStatePayload& p, int senderSlot);   // before the state is applied

}  // namespace coop::dev::pile_take_probe
