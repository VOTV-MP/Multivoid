// coop/world/church_state_sync.h -- the angry church's anger and harvests, the host's on every copy.
//
// Only the host's church rolls its herb (coop/world/spawn_authority refuses a client's trySpawnHerb), so a client's
// church kept the anger and harvests it loaded, and its eyes with them. Each run of the host's updEyes, the church's own
// show of both, sends them when they changed (EventCue kCueChurchState: x the anger, 0 or 1, y the harvests); a client
// writes them into its church and runs its own updEyes. A joiner needs no send: its world is the host's save, which
// carries both fields. Game thread.
#pragma once

#include <cstdint>

namespace coop::net { class Session; struct EventCuePayload; }

namespace coop::church_state_sync {

inline constexpr uint32_t kCueChurchState = 147;   // the host's church: x angry (0 or 1), y harvests

void Install(coop::net::Session* session);

// CLIENT: an EventCue; true when it was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

}  // namespace coop::church_state_sync
