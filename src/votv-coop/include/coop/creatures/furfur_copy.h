// coop/creatures/furfur_copy.h -- a guest's copies of the Furfurs: shown and faded at the host's word.
//
// The host runs every Furfur (coop/creatures/furfur_haunt). A guest's copy runs no `move` or `appear` of its own, so
// the map's own Furfur and a joiner's copies stay hidden; the host's FurfurState shows one (this machine's player its
// owner, its place, its `appear`) or fades it, and sets whom its eyes look at (coop/creatures/furfur_gaze). A state
// whose copy is not here yet waits, one a Furfur, the newest winning, until the world-actor lane announces the copy.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
struct FurfurStatePayload;
}  // namespace coop::net

namespace coop::furfur_copy {

// Whether a guest's `move` or `appear` of `furfur` is refused: a copy's, or the map's own Furfur's, but for the host's
// showing running its `appear`.
bool RefusesOwn(void* furfur, bool appear);

// The host's word on a Furfur (the dispatch checked the sender, the size and the fields).
void OnState(const coop::net::FurfurStatePayload& p);

// A world-actor mirror stands: a waiting state of it is applied.
void OnMirrorMaterialized(uint32_t eid, void* actor);

// The host destroyed that element: its waiting state goes.
void OnMirrorEnded(uint32_t eid);

// Session end: everything waiting goes.
void OnDisconnect();

// For the drill: the showings and vanishings the host has told this guest, and the last vanishing's haunted slot and
// sight.
struct DevStates {
    uint32_t shows = 0;
    uint32_t vanishes = 0;
    uint8_t slot = 0;
    bool seen = false;
};
DevStates DevRead();

}  // namespace coop::furfur_copy
