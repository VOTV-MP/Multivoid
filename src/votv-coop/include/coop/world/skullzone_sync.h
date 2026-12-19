// coop/world/skullzone_sync.h -- the skull ritual is the host's on every player's machine.
//
// skullzone_C (ue_wrap/actors/skullzone) decides its ritual from its own copies of the skulls: every 10 s its
// gatherSkulls counts the SIMULATING prop_sskull in its sphere, and at 7 its Activate sets the event, marks it `active`
// and makes the skulls heavy, damped and past interaction; its tick then spirals them, and once its `al` fills, bhole
// shows the hell portal, plays its sound, starts the void timeline and a second later progresses the hellportal
// achievement. A client whose copies of the skulls were parked never activated, and one whose copies simulated
// activated on its own. HOST: its zone's Activate and bhole are sent (EventCue kCueSkullzoneActive, then
// kCueSkullzonePortal, at the zone). CLIENT: the zone's tick, Activate and bhole are cancelled unless this lane runs
// them; the cues run the zone's own Activate and bhole, so the skulls, the portal, its sound, the void timeline and the
// achievement are this player's as the game makes them. The host's skulls' spiral crosses as their poses. Late join: at
// the joiner's world-ready the host sends the cues of the state its zone has reached. Game thread.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::skullzone_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueSkullzoneActive = 145;   // the host's zone activated, at x, y, z
inline constexpr uint32_t kCueSkullzonePortal = 146;   // the host's zone opened the portal

// The watches on skullzone_C. Idempotent; caches the session.
void Install(coop::net::Session* session);

// CLIENT: a cue the host sent that its zone was not here for yet runs once the zone stands. Game thread, once a tick.
void Tick();

// CLIENT: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: the state the host's zone reached, to the joiner in `slot` alone.
void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::skullzone_sync
