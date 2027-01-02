// coop/world/hole_sync.h -- the Hole Repair (the eventer's `rozitalHole` row) for every player.
//
// Its controller opens the Hole on the host alone. The bottom room and the Igetis are world actors
// (coop/world/world_actor_sync), the patrol's guards creatures (coop/creatures/npc_mirror_families) and the device a prop,
// so each is mirrored, and a guest's own births of them are refused (coop/world/shared_births). This lane carries what is left.
//   - The guards hunt every player. The game's sense stops at the host's own player, so the HOST hands a guard the nearest
//     guest it sees, by the game's own rules of sight. One that hunts a guest is renewed by that guest alone, so it lets go
//     of one who hid, died or left, and takes another. Its gun hangs on its skeleton, kept posed far from the host's view.
//   - A guard's shot is an instant. The HOST sends its turn and place, each guest fires a copy for the beam, and a guest
//     nearest on its line, ahead of the host too, takes its damage on its own machine (coop/player/player_hit).
//   - The Igetis's walk is one montage: the HOST sends where it stands, at its start and to a joiner; notifies run beams.
//   - The event ends once the host is far from a calmed Igetis: HOLD it while a living guest is still there.
// Game thread.

#pragma once

#include "coop/player/slot_count.h"
#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::hole_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueShotTurn = 187;    // a guard's shot: its pitch, yaw and roll, ahead of its place
inline constexpr uint32_t kCueShotAt = 188;      // its place: the copy is fired
inline constexpr uint32_t kCueIgetisPlay = 189;  // x = where the Igetis's montage stands, s (0 at its start); y, z = 0

void Install(coop::net::Session* session);

// HOST: the shots born since the last tick are sent.
void Tick();

// HOST: where the Igetis's walk stands, while it walks, to a joiner at its world-ready (coop/session/connect_replay).
void SendJoin(int slot);

// CLIENT, from event_cue_sync: true when the cue is this lane's.
bool OnCue(const coop::net::EventCuePayload& payload);

// CLIENT, from the world-actor lane: the Igetis's copy keeps its tick, which carries its beams' ends, and plays a walk
// that was waiting for it.
void OnMirrorMaterialized(void* actor);

void OnDisconnect();

// A body a guard's shot can strike: its player's slot, 0 the host, and where it stands.
struct Body {
    int slot;
    ue_wrap::FVector at;
};

// The slot of the body nearest along the shot's line from `from` in `dir`, a unit vector, among those the line passes
// within a body's width of; -1 none. `along` is how far down the line it stands.
int Struck(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, const Body* bodies, int count, float& along);

// [dev] What the drill reads: this peer's counts since the process started.
struct Counts {
    uint32_t inReach = 0;    // HOST: a guard free to take one had a living guest within its range, seen or not
    uint32_t sighted = 0;    // HOST: a guard saw a living guest it could hunt
    uint32_t handed = 0;     // HOST: ... and was handed to it
    uint32_t shots = 0;      // HOST: a guard's shots
    uint32_t delivered = 0;  // HOST: ... that crossed a guest's body
    uint32_t deliveredTo[coop::players::kMaxPeers] = {};  // HOST: ... the same, by the guest's slot
    uint32_t senses = 0;     // HOST: a guard's sense heard with a peer connected, its hunt or not
    uint32_t held = 0;       // HOST: the event's end put off for a guest still there
    uint32_t copies = 0;     // CLIENT: a guard's shot fired here
    uint32_t copyHits = 0;   // CLIENT: such a copy's own hit on this player, refused
    uint32_t copyHurts = 0;  // CLIENT: ... and let through (the red arm)
    uint32_t plays = 0;      // CLIENT: the Igetis's montage played here
    float joinFrom = -1.f;   // HOST: where the walk stood in the last cue sent to a joiner, s; -1 none sent
};
const Counts& Seen();

}  // namespace coop::hole_sync
