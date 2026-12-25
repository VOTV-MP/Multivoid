// coop/dev/access_red.h -- [dev] the red arms of the access drill (coop/dev/access_drill.h): the access_red row, which
// strikes one part of a password change made while the game runs. Read once, on any thread, and ignored outside a
// process the test rig started, since two of the arms stand on the host's admission. Header only: admission is in the
// net library, which links without the drills.

#pragma once

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::access_red {

inline const std::string& Arm() {
    static const std::string arm = [] {
        std::string v = coop::config::ResolveEnum(coop::config_registry::rows::access_red);
        if (v != "none" && coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
            UE_LOGW("access: access_red=%hs is ignored outside a process the test rig started", v.c_str());
            v = "none";
        }
        if (v != "none") UE_LOGW("access: [dev] access_red=%hs -- that part of a password change is struck", v.c_str());
        return v;
    }();
    return arm;
}

// The list's beat says nothing of the lock.
inline bool BeatStruck() { return Arm() == "beat"; }
// Admission judges by the password the session started with.
inline bool ValueStruck() { return Arm() == "value"; }
// A join caught between its challenge and its proof by a change has its tag judged.
inline bool StaleStruck() { return Arm() == "stale"; }

}  // namespace coop::dev::access_red
