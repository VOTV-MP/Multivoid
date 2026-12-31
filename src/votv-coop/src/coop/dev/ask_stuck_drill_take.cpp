// coop/dev/ask_stuck_drill_take.cpp -- one take of the ask-stuck drill's guest: the game's own take or hold of a prop's
// copy, followed from the press to how the guest's record of it ended.

#include "ask_stuck_drill_detail.h"

#include "coop/props/prop_act_request.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstdio>

namespace coop::dev::ask_stuck_drill::detail {

namespace {

namespace RQ = coop::prop_act_request;
namespace E  = ue_wrap::engine;
using coop::net::PropActReason;

// The take whose record is open.
struct Open {
    uint32_t eid = 0;
    uint16_t id = 0;
    uint64_t at = 0;
    bool atOnce = false;
    uint32_t refused[coop::net::kPropActReasons] = {};
    size_t expired = 0;
};
Open g_open;

const char* ReasonName(int reason) {
    static const char* const kNames[] = {"granted", "gone", "wrong family", "held", "out of reach", "queue full", "dead"};
    static_assert(sizeof(kNames) / sizeof(kNames[0]) == coop::net::kPropActReasons);
    return reason >= 0 && reason < coop::net::kPropActReasons ? kNames[reason] : "?";
}

}  // namespace

Miss TakePress(uint32_t eid, bool hold) {
    void* const copy = CopyOf(eid);
    if (!copy || !Me()) return Miss::NoCopy;
    g_open = Open{};
    g_open.eid = eid;
    for (int r = 0; r < coop::net::kPropActReasons; ++r)
        g_open.refused[r] = RQ::dev::RefusedCount(static_cast<PropActReason>(r));
    g_open.expired = RQ::dev::ExpiredPending();
    g_open.at = Now();
    bool flag = false;
    const bool ran = hold ? E::CallMainPlayerHoldObject(Me(), copy, flag)
                          : E::CallPutObjectInventory2(Me(), copy, false, flag);
    if (!ran) return Miss::VerbDidNotRun;
    g_open.id = RQ::dev::PendingId();
    g_open.atOnce = g_open.id == 0;
    if (g_open.atOnce && !CopyOf(eid)) return Miss::RanUnasked;
    return Miss::None;
}

// The record closed: a refusal the client took, a granted replay that took the copy, or a wait that ran out.
bool TakePoll(Ended& out, Miss& miss) {
    miss = Miss::None;
    out = Ended{};
    out.ms = Now() - g_open.at;
    if (g_open.atOnce) {
        out.end = End::AtOnce;
        return true;
    }
    if (RQ::dev::PendingId() == g_open.id) return false;
    for (int r = 1; r < coop::net::kPropActReasons; ++r) {
        if (RQ::dev::RefusedCount(static_cast<PropActReason>(r)) <= g_open.refused[r]) continue;
        out.end = r == static_cast<int>(PropActReason::QueueFull) ? End::QueueFull : End::Refused;
        out.reason = r;
        return true;
    }
    if (!CopyOf(g_open.eid)) out.end = End::Granted;
    else if (RQ::dev::ExpiredPending() > g_open.expired) out.end = End::Waited;
    else miss = Miss::ClosedBlind;
    return true;
}

// No record opens for it: the watch cannot ask about a copy it has no id for, so it cancels the call or lets it run.
// The verb's own answer, or the copy gone, says it ran; a copy that stands with the "Not ready yet" line shown was
// cancelled. Any other end is not one this drill can name.
Miss TakeUnbound(void* copy, bool hold, bool& taken) {
    taken = false;
    if (!copy || !Me()) return Miss::NoCopy;
    ue_wrap::CachedObjRef ref;
    ref.Set(copy);
    bool flag = false;
    const bool ran = hold ? E::CallMainPlayerHoldObject(Me(), copy, flag)
                          : E::CallPutObjectInventory2(Me(), copy, false, flag);
    if (!ran) return Miss::VerbDidNotRun;
    taken = flag || !ref.Get();
    return taken || RQ::dev::NotReadyShown() ? Miss::None : Miss::ClosedBlind;
}

void DescribeEnd(const Ended& e, char* out, size_t size) {
    const char* const how = e.end == End::Granted    ? "granted"
                            : e.end == End::Waited   ? "not asked by the wait"
                            : e.end == End::AtOnce   ? "not asked at once"
                            : e.end == End::NotReady ? "refused as not ready, with no id"
                            : e.end == End::Doubled  ? "taken here alone, with no id"
                            : e.end == End::KeyTaken ? "taken with no id, the host's ended by its key"
                                                     : "refused ";
    std::snprintf(out, size, "%s%s", how,
                  e.end == End::QueueFull || e.end == End::Refused ? ReasonName(e.reason) : "");
}

}  // namespace coop::dev::ask_stuck_drill::detail
