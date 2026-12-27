// coop/world/zero_gravity_show.h -- the zero gravity event's ship, light and hum on every guest, and a guest's photo.
//
// The event's placed trigger (trigger_agrav_C) runs on the host alone: it fades a ship in, puts a light at the player's
// camera and plays a hum while the props float. HOST: its begin and end, seen by coop/world/zero_gravity's watch on the
// trigger's cloak, go out as an EventCue, and the begin to a joiner while the event runs. While it runs, a guest's
// accepted photo that faces the ship is judged by the trigger's photoTaken, as the host's own is. CLIENT: its own
// placed trigger gets the script's calls for the cue: the cloak, the light on the camera, the hum. An end destroys that
// light as the game's script does, so a later begin in the same world has none. A session that ends while the ship is
// shown ends it here. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::zero_gravity_show {

// The EventCue id; the cue registry's ids are append-only. x = 1 the event began, 0 it ended.
inline constexpr uint32_t kCueZeroGravity = 169;

// Keeps the session, listens for a new world and for the guests' accepted photos. Called each time the install fanout
// runs.
void Install(coop::net::Session* session);

// HOST: the event's cloak goes up (begins) or comes down.
void OnHostCloak(bool begins);

// HOST: the ship to a joiner at its world-ready (coop/session/connect_replay), while the event runs.
void SendJoin(int slot);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// The session ended: a ship shown here goes.
void OnDisconnect();

}  // namespace coop::zero_gravity_show
