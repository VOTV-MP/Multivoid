// coop/dev/drill_fails.h -- [dev] the steps a drill's red run has failed. A red of several faults in one game says each
// step's failure with its own text and goes on; the verdict, said at the end, names every failed step, so the rig accepts
// it only where all of them stand. Game thread or the drill's own thread; one drill uses one list.

#pragma once

#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev {

struct DrillFails {
    std::string steps;  // "ask, cut": empty while none failed
    bool Any() const { return !steps.empty(); }
    void Add(const char* tag, const std::string& step, const std::string& why) {
        UE_LOGW("%hs: step %hs failed: %hs", tag, step.c_str(), why.c_str());
        if (steps != step && (steps.size() < step.size() + 2 ||
                              steps.compare(steps.size() - step.size() - 2, std::string::npos, ", " + step) != 0))
            steps += (steps.empty() ? "" : ", ") + step;
    }
    void Say(const char* tag) const {
        coop::rig_verdict::Say(tag, coop::rig_verdict::Outcome::Fail, "steps: %hs", steps.c_str());
    }
};

}  // namespace coop::dev
