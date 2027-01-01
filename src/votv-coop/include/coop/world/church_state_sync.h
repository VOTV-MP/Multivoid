// coop/world/church_state_sync.h -- the angry church's anger, harvests and scream, the host's on every copy.
//
// Only the host's church rolls its herb (coop/world/spawn_authority refuses a client's trySpawnHerb), so a guest's
// church kept the anger and harvests it loaded, and its eyes with them. The anger is set after the harvest has shown the
// eyes, and a calm returns before it shows them, so the state is read after the calls that change it: each harvestedHerb
// and each checkQuartz of the host's sends it as it stands (EventCue kCueChurchState: x the anger, y the harvests, z the
// scream a harvest that left eight or more plays). A guest writes it and runs its own updEyes, except for a church that
// calmed to nothing, whose eyes the host's own game leaves as they were. A joiner is told the state, without the scream,
// at its world-ready. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::church_state_sync {

inline constexpr uint32_t kCueChurchState = 212;  // x angry (0 or 1), y harvests, z scream (0 or 1)

void Install(coop::net::Session* session);

// CLIENT: an EventCue; true when it was this lane's. Game thread.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: the joiner's church is told the state as it stands. Game thread.
void SendJoin(int slot);

void OnDisconnect();

// [dev] A drill's hold on the host's send: while held nothing is sent. Cleared at a session's end.
void DevHold(bool held);

// [dev] What a client applied and heard this session, for the drills. Game thread.
struct Counts {
    uint32_t applied = 0;  // states written here
    uint32_t screams = 0;  // screams played here
};
Counts GetCounts();

}  // namespace coop::church_state_sync
