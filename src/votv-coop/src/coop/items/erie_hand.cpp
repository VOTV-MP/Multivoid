// coop/items/erie_hand.cpp -- see coop/items/erie_hand.h.

#include "coop/items/erie_hand.h"

#include "coop/creatures/serve_near.h"
#include "coop/net/session.h"
#include "coop/props/prop_drive_host.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>

namespace coop::erie_hand {
namespace {

namespace sg = ue_wrap::script_gate;
namespace SP = coop::served_player;

UE_FACT_FN(kRowLoneTimer, "erie_hand", L"prop_hook_erie_C", L"loneTimer", Declared);
constexpr int kTag = 0x45524844;  // 'ERHD'
constexpr float kMovedCm = 1.f;   // the timer's move is a jump; less is the body's own drift

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_asked = false;
// The hand whose timer runs now, and where it lay before.
void* g_hand = nullptr;
ue_wrap::FVector g_was{};

sg::Verdict OnTimerPre(const sg::Call& c) {
    g_hand = nullptr;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Host || !c.object ||
        !ue_wrap::engine::TryGetActorLocation(c.object, g_was))
        return sg::Verdict::Run;
    g_hand = c.object;
    SP::ServeNearest(c.object, g_was, SP::kPlayerPawn);  // not ready: the timer reads the host's player
    return sg::Verdict::Run;
}

void OnTimerPost(const sg::Call& c) {
    if (!g_hand || g_hand != c.object) return;
    g_hand = nullptr;
    SP::Unserve(c.object);
    ue_wrap::FVector now{};
    if (!ue_wrap::engine::TryGetActorLocation(c.object, now)) return;
    if (std::fabs(now.X - g_was.X) + std::fabs(now.Y - g_was.Y) + std::fabs(now.Z - g_was.Z) < kMovedCm) return;
    const bool streamed = coop::prop_drive_host::Coast(c.object, "Erie's hand home");
    UE_LOGI("erie_hand: a lone hand went to the bed at (%.0f, %.0f, %.0f)%s", now.X, now.Y, now.Z,
            streamed ? "" : " -- not streamed");
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_asked) return;
    g_asked = true;
    if (!sg::WatchName(kRowLoneTimer, kTag, &OnTimerPre, &OnTimerPost))
        UE_LOGE("erie_hand: the watch on loneTimer did not register -- a lone hand moves on the host alone");
}

}  // namespace coop::erie_hand
