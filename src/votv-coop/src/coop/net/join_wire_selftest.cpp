// coop/net/join_wire_selftest.cpp -- the Join's one promise to the message ahead of it: BuildSignature rides
// the Join's lane, reliable and ordered, so a host that reads the Join already holds the signature its sender
// sent. See coop/net/join_wire.h.

#include "coop/net/join_wire.h"

#include "session_lanes.h"  // co-located: LaneForKind, private to the net folder
#include "ue_wrap/core/log.h"

#include <mutex>

namespace coop::net {

bool RunJoinLaneSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        verdict = LaneForKind(ReliableKind::BuildSignature) == LaneForKind(ReliableKind::Join);
        if (verdict) UE_LOGI("join_wire lane selftest: PASS");
        else UE_LOGE("join_wire lane selftest FAIL: BuildSignature does not ride the Join's lane");
    });
    return verdict;
}

}  // namespace coop::net
