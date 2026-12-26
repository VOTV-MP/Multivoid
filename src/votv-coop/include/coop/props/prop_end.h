// coop/props/prop_end.h -- a local prop element's end of play, told when it happens. An end through
// K2_DestroyActor is evicted and told by the destroy seam (coop/props/prop_destroy_seam). Every other end the
// engine announces (a lifespan, a fall out of the world, a native Destroy, a parent's cascade) reaches this
// module through the death seam (coop/element/death_seam), which retires the element and, on the host, sends
// its PropDestroy. Whoever takes the element tells it, so one end is one message. What no seam announces is
// left to the scan (coop/props/registry_reaper). Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::prop_end {

// Cache the session and subscribe to the ends of prop elements. Idempotent. Game thread.
void Install(coop::net::Session* session);

// [dev] end_drill's read: how often this module told one id's end. Game thread.
namespace dev {
void WatchEnd(uint32_t eid);  // count this id's from nothing
uint32_t WatchedTold();
}  // namespace dev

}  // namespace coop::prop_end
