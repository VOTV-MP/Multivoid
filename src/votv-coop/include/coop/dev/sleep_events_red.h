// coop/dev/sleep_events_red.h -- [dev] the red arms of the sleep events drill (the sleep_events_<arm> rows), read by the
// product code they break: each removes one half, on the machine that has that half, and its run must say FAIL at its own
// leg (coop/dev/sleep_events_drill.h). Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::sleep_events_red {

enum class Red : uint8_t {
    NoWake,      // sleep_events_off, the host: a client's wake runs no wake event, and no client is told of a dreamer
    JoinOff,     // the host: a joiner's world-ready replay sends no dreamer
    JudgeOff,    // the host: a client's claim of a dream is taken unjudged
    CopyOn,      // the client: its game bears the sleep events' actors of its own
    LifeOff,     // the client: its rest report says alive and its pose keeps its health, dead or not
    PublishOff,  // the host: a bed moved for a client is not streamed
    NearOff,     // the host: the bed nearest the body is moved, whatever it slept in
    WokenOff,    // the host: the bed its own wake moved is not streamed
    GoneOff,     // the host: a dreamer's state equal to the last one broadcast is not sent
    LeaveOff,    // the host: a leaver's report stays alive, so its leaving reads as a wake
    Count,
};

// Is `red` set? The rows are read once. Any thread.
bool Is(Red red);

}  // namespace coop::dev::sleep_events_red
