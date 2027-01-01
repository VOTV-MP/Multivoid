// coop/world/greenfire_sync.h -- the green fire (greenfire_C) is one fire for every player.
//
// The level's greenFireSpawner_C bears it in the hour after midnight from the seventh day, behind the host's look test, and it
// takes 240 touches of an extinguisher to put out. It is a world actor (coop/world/world_actor_sync): a client's game bears none
// (coop/world/shared_births), and the host's is mirrored. This lane adds:
//   * the count: in the birth blob for a joiner, then one EventCue at each eighth touch left and at the last. The client's copy
//     is touched to the host's count, so its flame shrinks by the game's own script. It is MTA's shape for a server's roll:
//     the current value in a joiner's entity-add, then each change (CEntityAddPacket.cpp:381-430, CMapManager.cpp:684-700);
//   * a client's own spray: refused on its copy, for the host's ray of that spray puts the fire out (coop/props/fireext_sync);
//   * the ending: at the last touch the copy plays its own, and the host's destroy leaves the actor to finish it. A copy that
//     plays its ending bears nothing to its end, session or none (coop/world/shared_births).
// The copy's tick runs, for the fire's pull at a player's eyes is each player's own. A copy made during the ending is a
// copy without its flame, and its tick stays off. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::greenfire_sync {

// The EventCue id; the cue registry's ids are append-only. x = the touches left, y = the fire's element id.
inline constexpr uint32_t kCueGreenfireTouches = 219;

void Install(coop::net::Session* session);
void OnDisconnect();

// CLIENT, the world-actor lane's: a mirror was made, with its birth blob: the touches the host's had left.
void OnMirrorMaterialized(uint32_t eid, void* actor, const uint8_t* birth, uint8_t birthLen);

// CLIENT, the world-actor lane's: the host ended its actor. True when the copy is in its own ending and keeps the actor.
bool OnMirrorDestroyed(uint32_t eid);

// CLIENT: the host's count. True when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// CLIENT, the birth refusal's: whether `source` is a copy whose own ending this lane started and that still stands. The
// record is kept past the session's end: what such a copy bears stays the host's to bring.
bool IsEndingCopy(void* source);

// [dev] The drill's counters, since the process began. Game thread.
namespace dev {
uint32_t RefusedTouches();  // CLIENT: this player's touches refused on its copy
uint32_t EndedByItself();   // CLIENT: copies whose own ending removed them
}  // namespace dev

}  // namespace coop::greenfire_sync
