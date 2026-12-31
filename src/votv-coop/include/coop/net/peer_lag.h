// coop/net/peer_lag.h -- the bounds a host widens by a peer's round trip, shared by every lane that judges a client's
// claim against where the host last saw it.
//
// A client's shot or blast is judged against a position the host read a round trip ago, so a bound is its base reach
// plus the fastest the body moves times the round trip. The round trip is capped at one second: Source caps one-way
// latency plus interpolation at sv_maxunlag, 1 s (reference/source-sdk-2013/src/game/server/
// player_lagcompensation.cpp:34, :399), and sizes its lag-compensation radius the same way, a max speed times that 1 s
// cap (reference/source-sdk-2013/src/game/server/player.cpp:765). The round trip itself is the caller's: this header has
// no session, so a caller reads it from its own and passes the milliseconds in. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cmath>

namespace coop::net::peer_lag {

// The slack on a rocket's flight time: the shot's and the blast's receive times can drift apart (a stalled drain,
// the queue's pacing) though the lane delivers them in order.
inline constexpr float kRetransmitSlackMs = 1000.0f;

// The round trip when the session has not measured one yet, and the most of it a bound is widened by.
inline constexpr float kUnmeasuredRttMs = 500.0f;
inline constexpr float kMaxRttMs        = 1000.0f;

// The fastest a player and the witch car move, cm/s: a bound is widened by this times the round trip, never by the
// speed the host last read (a puppet's pose is set each frame and carries none). The player's value is the engine's
// default terminal speed, so a falling shooter is covered, not a sprint times a factor. Both values are provisional,
// for the drill to measure.
inline constexpr float kMaxPlayerSpeedCmS = 4000.0f;
inline constexpr float kMaxCarSpeedCmS    = 3000.0f;

// A session's measured round trip as a bound is widened by it: kUnmeasuredRttMs before its first sample, at most kMaxRttMs.
inline float BoundedRttMs(int sessionRttMs) {
    const float ms = sessionRttMs < 0 ? kUnmeasuredRttMs : static_cast<float>(sessionRttMs);
    return ms > kMaxRttMs ? kMaxRttMs : ms;
}

inline float Dist(const ue_wrap::FVector& a, const float b[3]) {
    const float dx = a.X - b[0], dy = a.Y - b[1], dz = a.Z - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The reach a body may travel in one round trip from where the host last saw it: its base, widened by its top speed.
inline float Slack(float maxSpeedCmS, float rttMs, float base) {
    return base + maxSpeedCmS * rttMs / 1000.0f;
}

}  // namespace coop::net::peer_lag
