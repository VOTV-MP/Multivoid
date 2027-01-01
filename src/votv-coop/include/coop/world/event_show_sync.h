// coop/world/event_show_sync.h -- what a story event's actor plays on the host's machine, played on every guest's.
//
// An event's sound and shake run in its actor's own script, on the machine the event runs on, which is the host's. One
// table holds a row for each: a cue id, the watched function, the entry of a graph or any call, before or after the
// body, and what the guest plays. Nothing is sent with nobody connected. A rumble is a moment, so a joiner after it is
// sent none. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::event_show_sync {

inline constexpr uint32_t kCueBoarWar = 192;     // the fossil boar war's rumble; the place is unused
inline constexpr uint32_t kCueHillRoller = 193;  // the hill roller's rumble, at x, y, z

// Store the session and register the rows' watches, once. Called every pump tick. Game thread.
void Install(coop::net::Session* session);

// CLIENT: an EventCue; true when it was this lane's. Game thread.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

// [dev] A drill's hold on one row's send: while held the host sends nothing for that cue. Cleared at a session's end.
void DevHold(uint32_t cue, bool held);

// [dev] What a client played this session, for the drills. Game thread.
struct Counts {
    uint32_t boarSounds = 0;  // the boar war's 2D sounds played
    uint32_t boarShakes = 0;  // its camera shake's call ran
    uint32_t rollers = 0;     // the hill roller's rumbles played
};
Counts GetCounts();

}  // namespace coop::event_show_sync
