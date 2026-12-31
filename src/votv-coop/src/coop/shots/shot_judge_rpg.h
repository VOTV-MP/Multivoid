// coop/shots/shot_judge_rpg.h -- HOST: a client's sampled rocket pose against the shot its report opened (shot_judge's
// PrepareRpgPose). Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
struct RpgRocketPose;
}
namespace coop::shots::ring {
struct Entry;
}

namespace coop::shots::judge::rpg_flight {

enum class Why : uint8_t { None, Envelope, Step };
const char* WhyName(Why why);

// The pose lies within the row's speed of the shot's origin since the report (the envelope) and of the last pose taken
// since it was taken (the step). A pose taken becomes the last; a refused one is counted once a rocket and cause, when
// `first` says so.
Why Judge(ring::Entry& e, const net::RpgRocketPose& pose, uint64_t nowMs, float rttMs, bool& first);

}  // namespace coop::shots::judge::rpg_flight
