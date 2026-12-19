// coop/session/code_join_end.h -- how a join by code is told to end: the once-only gate every ending passes, the map from
// join_progress's endings to a code join's, and their selftest. The types and the observer door are session_manager.h's.

#pragma once

#include "coop/net/end_reason.h"
#include "coop/session/join_progress.h"
#include "coop/session/session_manager.h"

#include <atomic>
#include <mutex>

namespace coop::session_manager {

// A join by code is armed when it is accepted, and its first ending takes the arming: that call tells the observers and every
// later ending of the same join (the cancel after an own-game refusal, the Reset after a Fail) finds it taken and tells nobody.
// An ending with no join armed is dropped, so a host or lobby join's end never reaches a code join's observers.
class CodeJoinEndGate {
public:
    void Arm() { armed_.store(true); }
    bool Armed() const { return armed_.load(); }

    // Once per distinct function, the first kMaxObservers kept.
    void AddObserver(CodeJoinEndObserver observer);

    // True when this call took the arming and told the observers, on the calling thread, outside the gate's lock.
    bool End(const CodeJoinEnd& end);

    static constexpr int kMaxObservers = 4;

private:
    std::atomic<bool>   armed_{false};
    std::mutex          mu_;
    CodeJoinEndObserver observers_[kMaxObservers] = {};
    int                 count_ = 0;
};

// The gate of the join by code in flight: the process has one.
CodeJoinEndGate& CodeJoinGate();

// A join_progress ending as a code join's: Joined and Cancelled carry no reason, Refused and LinkEnded carry the one told.
CodeJoinEnd CodeJoinEndFor(coop::join_progress::Ending how, coop::net::EndReason code);

// The gate's once-only rule, its observer list and the ending map, driven on local instances. Once-guarded; true when every arm passed.
bool RunCodeJoinEndSelftest();

}  // namespace coop::session_manager
