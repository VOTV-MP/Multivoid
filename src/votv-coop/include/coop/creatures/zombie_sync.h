// coop/creatures/zombie_sync.h -- a zombie's skin and its rise from the ground, the host's on every copy.
//
// The zombie family (npc_zombie_C and below) is the host's, and a client's copy is a mirror whose graph is refused
// (coop/creatures/npc_mirror_brain). Two things a player sees were each machine's own:
//   THE SKIN. The construction script picks one of `randomZombieSkin`, and it runs on every copy: each player saw another.
//   THE RISE. BeginPlay hides a zombie that is not yet `risen`; its landing, a random wait later, shows it and plays
//   `riseTL`, which lifts the mesh 3 m out of the ground while the animation's `rise` is set. A copy stood in plain view
//   from its birth and never rose.
// HOST: one word for each zombie (kCueZombie: its element id, its place in the skin list, its stage) behind every spawn
// the host sends of it, to a joiner's snapshot too, and one more when its timeline takes its first step. CLIENT: the word
// is kept until the copy ends; the copy wears that skin, hides while buried, and plays its own riseTL from the start.
// Game thread.

#pragma once

#include "coop/element/element.h"

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::zombie_sync {

inline constexpr uint32_t kCueZombie = 178;  // x = element id, y = place in the skin list or -1, z = Stage

enum class Stage : uint8_t { Buried = 0, Rising = 1, Out = 2 };

void Install(coop::net::Session* session);

// HOST: the spawn of an Npc element was sent to `slot` (-1: every player who was ready). Not a zombie: nothing.
void OnNpcSpawnSent(coop::element::ElementId eid, void* actor, int slot);

// CLIENT: the copy of element `eid` is installed and hidden or shown as a join wants it; and it ended.
void OnMirrorBound(coop::element::ElementId eid);
void OnMirrorEnded(coop::element::ElementId eid);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

}  // namespace coop::zombie_sync
