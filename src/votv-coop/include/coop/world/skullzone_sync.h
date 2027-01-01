// coop/world/skullzone_sync.h -- the skull ritual is the host's on every player's machine.
//
// skullzone_C (ue_wrap/actors/skullzone) decides its ritual from its own copies of the skulls: at 7 SIMULATING
// prop_sskull its Activate makes them heavy and past interaction, its tick spirals them, bhole opens the hell portal and a
// void timeline whose finish bears a reward and destroys the zone; succIn jumps that timeline to its end.
//   HOST   -- the four edges of its zone are sent (EventCue 204 to 207): activation, portal, closing (succIn), end.
//   CLIENT -- its zone's tick, Activate, bhole, succIn and timeline finish are refused, and anything but this player's own
//             fall into the portal. The cues run the zone's own edges; the end gives the running event back and destroys
//             the zone, bearing nothing (the host's reward crosses as a prop). The skulls in the sphere are held as the
//             activation holds them. Once the portal stands the tick runs again and only damps.
// A player's fall into the portal runs on that player's own machine; the host's zone does not end the puppet that falls.
// Late join: at the joiner's world-ready the host sends the activation and the portal its zone has reached. Game thread.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::skullzone_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueSkullzoneActive = 204;   // the host's zone activated, at x, y, z
inline constexpr uint32_t kCueSkullzonePortal = 205;   // the host's zone opened the portal
inline constexpr uint32_t kCueSkullzoneClosing = 206;  // the host's zone took every offering (succIn)
inline constexpr uint32_t kCueSkullzoneEnd = 207;      // the host's zone finished and is destroyed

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
