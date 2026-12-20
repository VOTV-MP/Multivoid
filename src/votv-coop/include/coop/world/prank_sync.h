// coop/world/prank_sync.h -- the eventer's jumping alien shows and hides as the host's does.
//
// The jumping alien (alienJump_C) waits hidden until a player enters its box, shows and hums, and soon throws props at
// player 0's camera, hides and ends. It is an eventer catch output on the world-actor lane, and a client's copy runs
// none of its begin play, box or throw (coop/world/spawn_authority), so the hidden flag is the host's: each run of the
// host's box, begin play (which shows it when `debug`) or throw sends a change of it (EventCue kCueAlienShow or
// kCueAlienHide, at the actor's place), and a joiner is sent every alien shown at its world-ready. A client's copy there
// shows, humming, or hides. Its end crosses as a world actor's. HOST and CLIENT. Game thread.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::prank_sync {

inline constexpr uint32_t kCueAlienShow = 148;   // the jumping alien at x, y, z shows
inline constexpr uint32_t kCueAlienHide = 149;   // it hides

void Install(coop::net::Session* session);

// CLIENT: an EventCue; true when it was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST, a joiner's world-ready: every alien that shows, to that slot.
// CLIENT: a world-actor mirror was made (world_actor_mirror); a jumping alien takes a cue that came before it.
void OnMirrorMaterialized(void* actor);

void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::prank_sync
