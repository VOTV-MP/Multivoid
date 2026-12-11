// coop/dev/bulk_record_drill_detail.h -- what the bulk record drill's two files share: bulk_record_drill.cpp (its arms, the
// observers and the host's fixture: the world, the basket and its fill) and bulk_record_drill_put.cpp (the bigput arm). A
// private header of those two files (src tree, not include/).

#pragma once

#include "harness/autotest/peer_signal.h"

#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::dev::bulk_record_drill::detail {

inline constexpr int kStepSec = 120;   // a bound on the other peer's step: INVALID only

extern std::string g_tag;                // the verdict tag, "bulkrecord-<arm>"
extern std::atomic<bool> g_said;         // this process said its verdict
extern std::atomic<uint32_t> g_eid;      // the container the arm is about
extern std::atomic<int> g_filled;        // the photo drives the host put into it
extern ue_wrap::CachedObjRef g_actor;    // the host's basket or box

// The first verdict wins: a later one (a second stream of the same key, an INVALID after a PASS) is never said.
template <class... A>
void Say(coop::rig_verdict::Outcome o, const char* fmt, A... a) {
    if (g_said.exchange(true)) return;
    coop::rig_verdict::Say(g_tag.c_str(), o, fmt, a...);
}

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("bulk-record: a game-thread task faulted -- what it was to read stays unread");
}

template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred) {
    return harness::autotest::peer_signal::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    });
}

// HOST: its player stands and its world has settled. CLIENT: its join is over and the host's puppet stands here.
bool HostWorldUp();
bool ClientJoined();

// HOST: the basket, enrolled with an element id and its inventory run (its eid told to the clients as the "container" signal),
// and the photo drives put into it past the blob ceiling; the host's content hash is the clients' final when `markFinal`.
bool PlaceBasket();
bool FillBasket(bool markFinal);

// "<hash> <count>" of the host's final contents, once it has said them.
bool Final(uint64_t& hash, uint32_t& count);

// bigput (bulk_record_drill_put.cpp), one per role.
void RunPutHost();
void RunPutClient();

}  // namespace coop::dev::bulk_record_drill::detail
