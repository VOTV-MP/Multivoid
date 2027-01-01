// coop/interactables/surface_wash.h -- how clean a sink, a toilet and a shower are (SurfaceWash), held by the host.
//
// Each keeps one saved scalar, `clean` (0 dirty, 1 clean), which its own cleanSponge raises (a sponge's stroke, a pressure
// washer's drop) and a toilet's use lowers by a roll of 0.1 to 0.15. Both ran on the machine of the player who did it alone. A
// client's body still runs at once on its copy; what it changed is asked of the host, which judges the sender (its world, the tool
// in its hand, its reach), changes its own copy and tells every client the value. The host's own change is told the same way, and a
// refused sender is told the value the host holds. Small changes add up until they pass a step, so a spray is a few messages, and
// no timer runs. A joiner has the values in the save it loads; those changed since the world began are told it again when it is
// ready. docs/props-buckets.md carries the lane.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct SurfaceWashPayload;
}  // namespace coop::net

namespace coop::surface_wash {

// A use's reach and a sponge's: the look-at trace's, doubled, as the ATV's wash takes it (atv_wash.cpp). A client's body
// farther from a fixture has its press refused.
inline constexpr float kHandReachUU = 400.0f;

// A fixture's save key as the wire carries it, empty when it has none. Game thread.
std::wstring KeyOf(void* actor);

// Idempotent: caches `session` and registers the watches on the three cleanSponge bodies and the toilet's use, once.
void Install(coop::net::Session* session);

// HOST: a client's change. CLIENT: the host's value. Game thread.
void OnMessage(coop::net::Session& session, const coop::net::SurfaceWashPayload& payload, uint8_t senderSlot);

// HOST: the values changed since this world began, to a client whose world is ready.
void QueueConnectBroadcastForSlot(int slot);

// Session end: the counters are said and cleared, the changes not yet sent dropped, the senders' budgets filled.
void OnDisconnect();

}  // namespace coop::surface_wash
