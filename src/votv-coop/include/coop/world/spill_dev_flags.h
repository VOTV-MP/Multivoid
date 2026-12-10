// coop/world/spill_dev_flags.h -- the spill drill's red arms, each read once from its config row. Not for any file but the
// spill lane's (spill_sync.cpp, spill_poo_step.cpp, spill_word_match.cpp).

#pragma once

#include "coop/config/config.h"

namespace coop::spill_sync {

// The clean drill's red arm: the lane does not take fallen leaves, so each peer keeps the ones its own spawner made.
inline bool LeavesLaneOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::leaves_lane_off);
    return off;
}

// The spill drill's blood step red arm: the lane does not take a bleeding body's marks, so each peer keeps its own.
inline bool BloodLaneOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::blood_lane_off);
    return off;
}

// The spill drill's world blood step red arm: a monster's or a body's blood is left to each peer's own copy.
inline bool WorldBloodOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::world_blood_off);
    return off;
}

// The spill drill's poo steps' red arms: the impact's splat is left to each peer's own copy, and the watch on a step is not made.
inline bool PooLaneOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::poo_lane_off);
    return off;
}
inline bool PooStepWatchOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::poo_step_watch_off);
    return off;
}

// The spill drill's rejoin red arm: a joiner is not sent the host's recorded blood and poo marks.
inline bool BloodReplayOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::blood_replay_off);
    return off;
}

// The spill drill's word trace: one line per host word a client matches or makes (spill_word_match.cpp), naming the decal and
// the decals at its place. Not a red arm; it only says what the lane did.
inline bool SpillWordTraceOn() {
    static const bool on = ::coop::config::ResolveFlag(::coop::config_registry::rows::spill_word_trace);
    return on;
}

}  // namespace coop::spill_sync
