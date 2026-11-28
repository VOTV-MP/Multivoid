// coop/world/skele_chair_sync.h -- the skeleton in the centre chair is the host's, and every player's.
//
// A level box (trigger_box_N_skeleChair, one touch, no filter) runs triggerBase_skeleChair_C::runTrigger: it turns the
// centre chair (the prop_seat_C keyed centerChair, else the first seat) to the trigger's rotation, makes it static, and
// spawns a skeletonChair_C, a plain actor no lane carries and the game does not save, at the trigger. Each machine ran
// its own box for whoever touched it there, so the skeleton sat in one player's chair alone.
//   HOST   -- its trigger's run (its box, touched by its player or a client's puppet) is sent to every client (EventCue
//             141, the trigger's place); a joiner is sent it at its world-ready while the host's skeleton stands.
//   CLIENT -- its own run is refused; on the cue it runs its trigger once, as the host's ran, unless a skeleton already
//             sits there. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::skele_chair_sync {

// The EventCue id; the cue registry's ids are append-only.
inline constexpr uint32_t kCueSkeleChair = 141;   // the host's skeleton chair trigger ran, at x, y, z

void Install(coop::net::Session* session);

// The watch, retried until registered; a client's cue waiting for its world. Game thread, once a tick.
void Tick();

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: the skeleton, to a joiner at its world-ready (coop/session/connect_replay). Game thread.
void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::skele_chair_sync
