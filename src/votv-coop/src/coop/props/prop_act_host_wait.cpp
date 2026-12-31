// coop/props/prop_act_host_wait.cpp -- the host's log of an ask that waits at the head of its queue: what it waits for, once per
// cause and occupant, and how long it took when it leaves. See coop/props/prop_act_host.h.

#include "prop_act_host_detail.h"  // co-located private header: the slot's head stamps

#include "coop/net/net_clock.h"
#include "ue_wrap/core/log.h"

#include <iterator>

namespace coop::prop_act_host::detail {
namespace {

// A head older than this is named: an honest wait ends in milliseconds, and the client gives up at its own bound
// (prop_act_replay.cpp).
constexpr uint64_t kSlowHeadMs = 2000;

// In WaitCause's order, and last the head no tick has judged: there was no token for it.
constexpr const char* kCauseNames[] = {"not world-ready", "another ask's reservation", "no body", "held key",
                                       "feedback seams", "contents owed", "not judged"};
static_assert(std::size(kCauseNames) == kWaitCauses + 1, "a name for every cause, and for the head not judged");

}  // namespace

void NoteHeadWaits(Slot& sl, WaitCause cause) {
    ++sl.waits[static_cast<int>(cause)];
    sl.headCause = cause;
    if (!sl.headSinceMs) sl.headSinceMs = coop::net::NowMs();
}

void SaySlowHead(uint8_t slot, Slot& sl, uint16_t headId) {
    const Queued* const head = sl.queue.Front();
    if (!head || head->req.id != headId) return;   // it left, and the one behind it has not been offered yet
    const uint64_t waited = coop::net::NowMs() - head->arrivedMs;
    if (waited < kSlowHeadMs) return;
    const int cause = sl.headSinceMs ? static_cast<int>(sl.headCause) : kWaitCauses;
    if (sl.waitSaid & (1u << cause)) return;
    sl.waitSaid |= 1u << cause;
    UE_LOGW("prop_act: slot %u's ask id %u (family %u, eid %u) has waited %llu ms: %s", static_cast<unsigned>(slot),
            static_cast<unsigned>(head->req.id), static_cast<unsigned>(head->req.family),
            static_cast<unsigned>(head->req.eid), static_cast<unsigned long long>(waited), kCauseNames[cause]);
}

void SayHeadLeft(uint8_t slot, Slot& sl, const Queued& q, const char* outcome) {
    sl.headSinceMs = 0;
    SayLeft(slot, q, outcome);
}

void SayLeft(uint8_t slot, const Queued& q, const char* outcome) {
    const uint64_t waited = coop::net::NowMs() - q.arrivedMs;
    if (waited < kSlowHeadMs) return;
    UE_LOGI("prop_act: slot %u's ask id %u (family %u, eid %u) left the queue after %llu ms (%s)", static_cast<unsigned>(slot),
            static_cast<unsigned>(q.req.id), static_cast<unsigned>(q.req.family), static_cast<unsigned>(q.req.eid),
            static_cast<unsigned long long>(waited), outcome);
}

}  // namespace coop::prop_act_host::detail
