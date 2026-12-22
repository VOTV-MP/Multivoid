// coop/world/rozital_hole_sync.h -- event_bottomHoleController_C and its grate/fence opening on every peer.
//
// On overlap, event_bottomHoleController_C spawns prop_rozitalBeacon_C actors and a static grate prop
// (all ride the prop lane), destroys holeGrate, and sets holeFence's StaticMesh mobility to Movable.
//   HOST   -- polls live event_bottomHoleController_C actors (EventCue 152) and watches the overlap
//             trigger (EventCue 153). SendJoin replays live controllers.
//   CLIENT -- refuses its own overlap (no double-spawned beacons/props); spawns the mirror controller
//             on 152 and destroys holeGrate + unlocks holeFence StaticMesh mobility on 153.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::rozital_hole_sync {

inline constexpr uint32_t kCueRozitalHoleAt   = 152;  // x, y, z = controller world location
inline constexpr uint32_t kCueRozitalHoleFire = 153;  // x, y, z = host overlap fired

void Install(coop::net::Session* session);
void Tick();
bool OnCue(const coop::net::EventCuePayload& p);
void SendJoin(int slot);
void OnDisconnect();

}  // namespace coop::rozital_hole_sync
