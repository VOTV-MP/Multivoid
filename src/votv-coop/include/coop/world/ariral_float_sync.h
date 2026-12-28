// coop/world/ariral_float_sync.h -- the Ariral float (trigger_agrav_C, the `agrav` event) for every player.
//
// The event runs on the host alone. HOST: at each step of the trigger's graph, a body it has lifted is put under the host's
// drive stream (coop/props/prop_drive_host), and once it has dropped the last they coast there to their rest, so every
// peer's copy, a joiner's too, is where the host's is. The show is the trigger's own, its shimmer, a light on the camera
// and a hum: its begin and end go as EventCue 185 and 186, the begin again to a guest who joins during it. CLIENT: plays the
// show on the level's trigger, which every machine has and only the host's runs. Game thread.

#pragma once

#include <cstdint>
#include <vector>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::ariral_float_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueBegin = 185;
inline constexpr uint32_t kCueEnd   = 186;

void Install(coop::net::Session* session);

// HOST: slot `slot`'s world is ready: the show's begin, while the float runs.
void SendJoin(int slot);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

// The float drill's reads (coop/dev/float_drill). Game thread.
namespace dev {

// HOST: the props the float has lifted, until it is over.
std::vector<void*> Lifted();

// Whether this peer's trigger hums and lights its camera.
bool Showing();

}  // namespace dev

}  // namespace coop::ariral_float_sync
