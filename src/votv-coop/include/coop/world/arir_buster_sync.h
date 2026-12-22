// coop/world/arir_buster_sync.h -- arirBusterSpawner_C's fakeRadarWalker_C blip on every peer.
//
// arirBusterSpawner_C's ReceiveBeginPlay immediately destroys itself; its prop children
// (prop_lamp_blinker_C, prop_notebook_busterSpawner_C) already cross on the prop lane. Only
// fakeRadarWalker_C (the moving radar blip) has no lane.
//   HOST   -- polls live fakeRadarWalker_C actors and relays their location (EventCue 154) and
//             end of life (EventCue 155). SendJoin sends active walkers.
//   CLIENT -- spawns a mirror fakeRadarWalker_C and moves it to the host's reported location,
//             destroying it on 155.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::arir_buster_sync {

inline constexpr uint32_t kCueRadarWalkerAt  = 154;  // x, y, z = walker world location
inline constexpr uint32_t kCueRadarWalkerEnd = 155;  // host walker destroyed

void Install(coop::net::Session* session);
void Tick();
bool OnCue(const coop::net::EventCuePayload& p);
void SendJoin(int slot);
void OnDisconnect();

}  // namespace coop::arir_buster_sync
