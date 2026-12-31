// coop/creatures/firetank_sync.h -- the Firetank (firetank_C) and the box it is dropped in (firetankDeploy_C).
//
// Both are listed world actors (coop/world/world_actor_sync): the host's game bears them and each other player has a copy
// that takes the host's place. What the pose does not carry is here:
//   - the box's fall is its own tick's, from a height its begin play reads off the ground below it. A copy is born where the
//     host's box already lies, so it would read none: the host's height and how far the fall is come with the copy's birth;
//   - the flame (flamethrower_C, a child actor) goes on and off by the host's (EventCue 184, x the Firetank's element id, y 1
//     on or 0 off), and a copy is born with it as it is. A copy's flame burns nobody: its tick, which burns, stays off;
//   - the flame's ignite of a guest's body goes to that guest (coop/creatures/creature_hit, coop/player/player_damage), at
//     most once a second, since the flame asks for it every frame.
// A Firetank is saved. What stands in the host's world from the save is enrolled as a guest joins, and the guest's own load
// of it is refused (coop/world/shared_births). Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}

namespace coop::firetank_sync {

// EventCue: a Firetank's flame. Append-only wire id (coop/world/event_cue_sync).
inline constexpr uint32_t kCueFlame = 184;

// The most bytes a birth of this lane takes: the box's height and the share of its fall that is done, two floats.
inline constexpr size_t kBirthMax = 2 * sizeof(float);

// Store the session and take the watch, once.
void Install(coop::net::Session* session);

// HOST: the Firetanks standing in the world with no element get one, ahead of a joiner's world-actor snapshot.
void EnrolStanding();

// HOST: what the birth of `actor` carries, into `out` (kBirthMax); its length, 0 for an actor that is not of this lane.
uint8_t ReadBirth(void* actor, uint8_t* out);

// CLIENT: a copy was made with this birth. A copy of another class is left alone.
void OnMirrorMaterialized(void* actor, const uint8_t* birth, uint8_t len);

// CLIENT: the host's flame went on or off. False when the cue is not this lane's.
bool OnCue(const coop::net::EventCuePayload& payload);

// Whether `actor` is the flame of a Firetank (a flamethrower_C whose parent actor is a firetank_C), whose copy burns
// nobody.
bool IsFlame(void* actor);

// HOST: whether an ignite `flame` made on the body of `slot` is to be sent now. Always true for anything else.
bool IgniteDue(void* flame, uint8_t slot);

void OnDisconnect();

}  // namespace coop::firetank_sync
