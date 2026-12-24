// coop/dev/hill_roller_drill.cpp -- see coop/dev/hill_roller_drill.h.

#include "coop/dev/hill_roller_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/hill_roller_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <string>

namespace coop::dev::hill_roller_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace HR = coop::hill_roller_sync;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char* kTag      = "hill-roller";
constexpr int         kStepSec  = 120;  // a bound on the other peer's step: INVALID only
constexpr int         kJudgeSec = 20;   // the time the cue is given after the host's act, then it is judged
constexpr float       kAsideCm  = 3000.f;

constexpr const wchar_t* kBoxFn =
    L"BndEvt__hillRollerSpawner_Box_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature";

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("hill-roller-drill: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms for at most `seconds`. With `judged`, a miss is the caller's to judge.
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred, bool judged = false) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    }, !judged);
}

void RunHost() {
    if (!WaitGT("the host's world settled and the object index caught up", 360, [] {
            return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        }))
        return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return;
    bool ran = false;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const cls = ue_wrap::object_index::ClassByName(L"hillRollerSpawner_C");
        ue_wrap::FVector at{};
        if (!cls || !E::TryGetActorLocation(me, at)) return;
        void* const roller = E::SpawnActor(cls, {at.X + kAsideCm, at.Y, at.Z + 500.f});
        ue_wrap::ParamFrame f(roller ? R::FindFunction(R::ClassOf(roller), kBoxFn) : nullptr);
        ran = f.valid() && f.Set<void*>(L"OtherActor", me) && ue_wrap::Call(roller, f);
    });
    if (!ran) {
        RV::Say(kTag, RV::Outcome::Invalid, "a hill roller could not be born or its box did not run");
        return;
    }
    PS::Mark("rolled");
    std::string word;
    if (!PS::AwaitText("heard", word, kStepSec)) return;
    if (word == "ok") RV::Say(kTag, RV::Outcome::Pass, "the host's hill roller went off and the client played its rumble once");
    else UE_LOGI("hill-roller-drill: HOST the client has judged");
}

void RunClient() {
    if (!WaitGT("this client's join complete", 480, [] {
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
        }))
        return;
    PS::Mark("client_ready");
    if (!PS::Await("rolled", 2 * kStepSec)) return;
    WaitGT("the rumble", kJudgeSec, [] { return HR::Played() > 0; }, true);
    ::Sleep(2000);   // a second one would be here by now
    uint32_t played = 0;
    OnGT([&] { played = HR::Played(); });
    PS::Mark("heard", played == 1 ? "ok" : "-");
    if (played != 1) RV::Say(kTag, RV::Outcome::Fail, "on this client: the host's hill roller rumbled %u time(s), not once", played);
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::hill_roller_drill
