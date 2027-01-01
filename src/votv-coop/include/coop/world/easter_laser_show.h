// coop/world/easter_laser_show.h -- the angry Easter bunny's lasers are seen by every player.
//
// The bunny's shots are the host's alone (coop/world/spawn_authority refuses a client's), and a laser is no actor that
// crosses, so a client saw none. HOST: a laser draws each segment with a beam call, a pre hook's event; for its first
// segment the segment's start and end are sent (EventCue 216, then 217). CLIENT: the second shows that shot with no laser
// (ue_wrap/actors/red_laser). Its bounces are not sent. A hit on a client's body is the host's laser's, delivered
// (coop/creatures/creature_hit). A shot is a moment: a joiner after it is sent none. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::easter_laser_show {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueLaserFrom = 216;  // the segment's start
inline constexpr uint32_t kCueLaserTo = 217;    // its end; shows the shot 216 placed

// Every pump tick: the session stored, and the hook put on once its function resolves.
void Install(coop::net::Session* session);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

// [dev] A drill's hold on the host's send, and its counts: on the host the first segments its lasers have drawn, held or
// not; on a client the shots shown there. Game thread.
void DevHold(bool held);
uint32_t DevFired();
uint32_t DevShown();

}  // namespace coop::easter_laser_show
