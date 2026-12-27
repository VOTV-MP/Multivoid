// coop/props/prop_end.cpp -- see coop/props/prop_end.h.

#include "coop/props/prop_end.h"

#include "coop/dev/end_red.h"   // [dev] end_drill's mute of the end handler
#include "coop/element/death_seam.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_element_tracker.h"  // RetireDeadLocal
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdint>

namespace coop::prop_end {
namespace {

// Cached by Install, it lives for the process.
std::atomic<coop::net::Session*> g_session{nullptr};

uint64_t g_told = 0;  // ends told here, for the log's rate
uint32_t g_watched = 0, g_watchedTold = 0;  // [dev] end_drill's one id and how often it was told

// A Prop element's end of play, handed out by the death seam's drain. Every role retires the element; only the
// host, with a peer connected, says so.
void OnPropEnd(const coop::element::death_seam::Death& death) {
    UE_ASSERT_GAME_THREAD("prop_end::OnPropEnd");
    if (death.streamedOut) return;  // the actor was not destroyed and may come back; the scan keeps it too
    if (death.mirror) return;       // its owner's destroy takes a mirror
    namespace ER = coop::dev::end_red;
    if (ER::Armed() && ER::Is(ER::Red::Prop, death.actor)) return;   // [dev] end_drill's control
    if (ER::Props()) return;                                         // [dev] end_red=props: this handler alone
    const auto retired = coop::prop_element_tracker::RetireDeadLocal(death.eid, death.actor, death.actorIndex, death.actorSerial);
    // Not taken: the destroy seam had it and has told it, or a rebind moved the element onto a successor.
    if (!retired.taken || !retired.tellable) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return;
    coop::net::PropDestroyPayload dp{};
    dp.key.len   = 0;  // eid only: the receiver resolves its mirror by the host-range eid
    dp.elementId = static_cast<uint32_t>(death.eid);
    s->SendPropDestroy(dp);
    if (dp.elementId == g_watched) ++g_watchedTold;
    // A burst ends hundreds in one drain: the first few are said, then every 64th.
    if (++g_told <= 5 || g_told % 64 == 0)
        UE_LOGI("prop_end: eid %u ended -- PropDestroy(eid) sent (%llu so far)", dp.elementId,
                static_cast<unsigned long long>(g_told));
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_endsHeard = false;
    if (!s_endsHeard)
        s_endsHeard = coop::element::death_seam::Install() &&
                      coop::element::death_seam::Subscribe(coop::element::ElementType::Prop, &OnPropEnd);
}

namespace dev {
void WatchEnd(uint32_t eid) {
    g_watched = eid;
    g_watchedTold = 0;
}
uint32_t WatchedTold() { return g_watchedTold; }
}  // namespace dev

}  // namespace coop::prop_end
