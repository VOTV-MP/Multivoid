// coop/creatures/murderfur_host.cpp -- see coop/creatures/murderfur_host.h.

#include "coop/creatures/murderfur_host.h"

#include "coop/creatures/family_prop.h"
#include "coop/element/element.h"
#include "coop/net/session.h"
#include "coop/props/prop_drive_host.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>

namespace coop::murderfur_host {
namespace {

namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowReceiveTick, "murderfur_host", L"murderKerfur_C", L"ReceiveTick", Declared);

constexpr int kTagTick = 0x4D465401;  // 'MFT' 1

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchTried = false;  // game thread

// Claimed at each tick once the kerfur has an element id: idempotent, and taken again after a hand that had it
// let go. A claim of one in a hand is refused, so a player carries it as in single player.
void OnTickPost(const sg::Call& c) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host || !c.object) return;
    if (coop::family_prop::HostEidOf(c.object) == coop::element::kInvalidId) return;  // its first tick: not enrolled yet
    coop::prop_drive_host::Claim(c.object, "murderfur");
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    if (sg::WatchName(kRowReceiveTick, kTagTick, nullptr, &OnTickPost))
        UE_LOGI("murderfur_host: the watch on the murder kerfur's tick is registered -- a host streams its walking");
    else
        UE_LOGE("murderfur_host: the watch on the murder kerfur's tick was refused -- guests see it stand still");
}

}  // namespace coop::murderfur_host
