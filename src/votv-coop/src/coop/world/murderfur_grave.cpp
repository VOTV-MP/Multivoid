// coop/world/murderfur_grave.cpp -- see coop/world/murderfur_grave.h.
//
// 0.9.0n. digOut raises `step`, turns the tick on and plays the sound; the tick moves the pivot to points[step+1] and turns
// itself off, and from step 7 on it bears the kerfur and the dirt hole and destroys the grave. BeginPlay arms a 600 s timer
// on attemptDigout, which calls digOut. The shovel's dig notify and the rake call digOut on the grave their trace hit.

#include "coop/world/murderfur_grave.h"

#include "coop/dev/murderfur_red.h"  // [dev] the drill's red arms
#include "coop/net/protocol.h"       // ambient_fixture::kGraveLastStep
#include "coop/net/session.h"
#include "coop/world/spawn_authority.h"  // IsActiveClientSession

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>

namespace coop::murderfur_grave {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace RED = coop::dev::murderfur_red;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowDigOut, "murderfur_grave", L"murderKerfuroDig_C", L"digOut", Declared);
UE_FACT_FN(kRowAttemptDigout, "murderfur_grave", L"murderKerfuroDig_C", L"attemptDigout", Declared);

constexpr int kTagDig = 0x4D464701;    // 'MFG' 1
constexpr int kTagTimer = 0x4D464702;  // 'MFG' 2

std::atomic<coop::net::Session*> g_session{nullptr};
void (*g_dug)() = nullptr;                      // game thread, as all below
uint32_t (*g_numberOf)(void* grave) = nullptr;
void (*g_ask)(uint32_t number, const ue_wrap::FVector& place) = nullptr;
bool g_applying = false;                        // our own digOut for the host's step is running
uint32_t g_runsInScope = 0;                     // [dev] RunsInScope()
bool g_watchTried = false;

// Whether a grave here is a copy, which does nothing by itself.
bool IsCopy() {
    if (coop::spawn_authority::IsActiveClientSession()) return true;
    // [dev] red: the refusals run on a host with no guest, which they must never do.
    auto* s = g_session.load(std::memory_order_acquire);
    return RED::Is(RED::Red::Alone) && s && s->running() && s->role() == coop::net::Role::Host && !s->connected();
}

sg::Verdict OnDigPre(const sg::Call& call) {
    if (!call.object || g_applying || !IsCopy()) return sg::Verdict::Run;
    const uint32_t number = g_numberOf ? g_numberOf(call.object) : 0;
    if (!number) {
        UE_LOGI("murderfur_grave: a dig on a grave the host has not numbered -- cancelled, nothing is asked");
        return sg::Verdict::Cancel;
    }
    ue_wrap::FVector at{};
    ue_wrap::engine::TryGetActorLocation(call.object, at);
    if (g_ask) g_ask(number, at);
    return sg::Verdict::Cancel;
}

void OnDigPost(const sg::Call&) {
    if (!coop::spawn_authority::IsActiveClientSession() && g_dug) g_dug();
}

sg::Verdict OnTimerPre(const sg::Call& call) {
    if (!call.object || !IsCopy() || RED::Is(RED::Red::Timer)) return sg::Verdict::Run;
    UE_LOGI("murderfur_grave: the copy's own dig timer is refused");
    return sg::Verdict::Cancel;
}

}  // namespace

void SetFixtureLane(void (*dug)(), uint32_t (*numberOf)(void* grave)) {
    g_dug = dug;
    g_numberOf = numberOf;
}

void SetDigAsk(void (*ask)(uint32_t number, const ue_wrap::FVector& place)) { g_ask = ask; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    const bool dig = sg::WatchName(kRowDigOut, kTagDig, &OnDigPre, &OnDigPost);
    const bool timer = sg::WatchName(kRowAttemptDigout, kTagTimer, &OnTimerPre, nullptr);
    if (dig && timer)
        UE_LOGI("murderfur_grave: the grave's digOut and attemptDigout are watched");
    else
        UE_LOGE("murderfur_grave: a watch on the grave was refused (digOut=%d attemptDigout=%d) -- a client's grave may dig "
                "by itself", dig ? 1 : 0, timer ? 1 : 0);
}

void OnDisconnect() { g_session.store(nullptr, std::memory_order_release); }

uint8_t WireStep(void* grave) {
    int step = 0;
    if (!AC::ReadGraveStep(grave, step)) return 0;
    return static_cast<uint8_t>(std::clamp(step, 0, static_cast<int>(coop::net::ambient_fixture::kGraveLastStep)));
}

bool Finished(void* grave) { return WireStep(grave) >= coop::net::ambient_fixture::kGraveLastStep; }

void Apply(void* grave, uint32_t number, uint8_t step, bool first) {
    int own = 0;
    if (!AC::ReadGraveStep(grave, own)) return;
    if (first && !RED::Is(RED::Red::Join)) {
        const bool done = AC::WriteGraveStep(grave, step) && ue_wrap::engine::SetActorTickEnabled(grave, true);
        UE_LOGI("murderfur_grave: grave %u step %u applied, first (written=%d)", number, step, done ? 1 : 0);
        return;
    }
    if (RED::Is(RED::Red::Step) || static_cast<int>(step) <= own) return;
    AC::WriteGraveStep(grave, step - 1);
    g_applying = true;
    const bool ran = AC::DigGrave(grave);
    g_applying = false;
    if (ran) ++g_runsInScope;
    UE_LOGI("murderfur_grave: grave %u step %u applied, later (dug=%d)", number, step, ran ? 1 : 0);
}

uint32_t RunsInScope() { return g_runsInScope; }

}  // namespace coop::murderfur_grave
