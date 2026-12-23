// coop/dev/story_trigger_drill.cpp -- see coop/dev/story_trigger_drill.h.

#include "coop/dev/story_trigger_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/roz_ship.h"
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::story_trigger_drill {
namespace {

namespace E   = ue_wrap::engine;
namespace PS  = harness::autotest::peer_signal;
namespace R   = ue_wrap::reflection;
namespace Roz = ue_wrap::roz_ship;
namespace RV  = coop::rig_verdict;
namespace WI  = ue_wrap::world_instances;

constexpr const char* kTag      = "story-trigger";
constexpr int         kStepSec  = 120;   // a bound on the other peer's step: INVALID only
constexpr int         kJudgeSec = 20;    // the time an effect is given after the host's act, then it is judged
constexpr int         kGoneSec  = 60;    // the ship's: a 3 s wait and its whole attack come first

constexpr const wchar_t* kTrigger = L"trigger_bloodSkeleton_C";
constexpr const wchar_t* kBlood   = L"decal_skeletonBlood_C";
constexpr const wchar_t* kStepper = L"stepper_C";
constexpr const wchar_t* kShip    = L"roz_anim_C";

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("story-trigger-drill: a game-thread task faulted -- what it was to read stays unread");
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

int32_t Count(const wchar_t* cls) {
    void* found[64];
    return WI::Find(cls, found, 64);
}

void* One(const wchar_t* cls) {
    void* one[1];
    return WI::Find(cls, one, 1) > 0 ? one[0] : nullptr;
}

// The stepper nearest `at`: the host's choice, found here by its place.
void* StepperAt(const ue_wrap::FVector& at) {
    void* found[64];
    const int32_t n = WI::Find(kStepper, found, 64);
    void* best = nullptr;
    float bestSq = 0.f;
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector p{};
        if (!E::TryGetActorLocation(found[i], p)) continue;
        const float dx = p.X - at.X, dy = p.Y - at.Y, dz = p.Z - at.Z, sq = dx * dx + dy * dy + dz * dz;
        if (best && sq >= bestSq) continue;
        best = found[i];
        bestSq = sq;
    }
    return best;
}

bool Walking(void* stepper) {
    int32_t off = -1;
    uint8_t mask = 0;
    return stepper && R::FindBoolProperty(R::ClassOf(stepper), L"walking", off, mask) && off >= 0 &&
           (static_cast<uint8_t*>(stepper)[off] & mask) != 0;
}

bool RunTrigger(void* object) {
    ue_wrap::ParamFrame f(object ? R::FindDispatchFunctionCached(R::ClassOf(object), L"runTrigger") : nullptr);
    return f.valid() && f.Set<void*>(L"owner", nullptr) && f.Set<int32_t>(L"index", 0) && ue_wrap::Call(object, f);
}

// The ship before anything ran it.
bool ShipFresh() {
    Roz::State st;
    return Roz::Read(One(kShip), st) && !st.active && !st.gone && st.windup <= 0.f;
}

bool Judged() {
    std::string word;
    if (!PS::AwaitText("seen", word, kStepSec)) return false;
    if (word == "ok") return true;
    UE_LOGI("story-trigger-drill: HOST the client has judged");
    return false;
}

// ---- the host ----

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

    bool fresh = false, ran = false;
    ue_wrap::FVector at{};
    void* stepper = nullptr;
    OnGT([&] {
        fresh = One(kTrigger) && Count(kBlood) == 0 && ShipFresh();
        stepper = One(kStepper);
        fresh = fresh && stepper && E::TryGetActorLocation(stepper, at);
    });
    if (!fresh) {
        RV::Say(kTag, RV::Outcome::Invalid, "the host's world does not hold the four unspent: the blood skeleton, a stepper, the ship");
        return;
    }
    OnGT([&] { ran = RunTrigger(One(kTrigger)); });
    PS::Mark("blood", ran ? "ran" : "-");
    if (!Judged()) return;

    char text[96];
    std::snprintf(text, sizeof(text), "%.0f %.0f %.0f", at.X, at.Y, at.Z);
    PS::Mark("stepper", text);
    std::string word;
    if (!PS::AwaitText("own", word, kStepSec)) return;
    if (word != "ok") {   // the client's own run, judged there
        UE_LOGI("story-trigger-drill: HOST the client has judged");
        return;
    }
    OnGT([&] { ran = RunTrigger(StepperAt(at)); });
    if (!Judged()) return;

    OnGT([&] { ran = RunTrigger(One(kShip)); });
    PS::Mark("ship", "ran");
    if (!Judged()) return;
    OnGT([&] { ran = Roz::CallSphereEntered(One(kShip), coop::players::Registry::Get().Local()); });
    PS::Mark("attack", ran ? "ran" : "-");
    if (!Judged()) return;
    RV::Say(kTag, RV::Outcome::Pass,
            "the client has the skeleton's blood, its stepper walked for the host's run alone, its ship wound up and vanished");
}

// ---- the client ----

// Says `ok` or this client's FAIL to the host.
bool Seen(bool ok, const char* what) {
    PS::Mark("seen", ok ? "ok" : "-");
    if (!ok) RV::Say(kTag, RV::Outcome::Fail, "on this client: %s", what);
    return ok;
}

void LogWorld(const char* when) {
    Roz::State st;
    const bool read = Roz::Read(One(kShip), st);
    UE_LOGI("story-trigger-drill: %s -- blood trigger %d, blood %d, steppers %d, ship read=%d windup=%.2f active=%d gone=%d", when,
            Count(kTrigger), Count(kBlood), Count(kStepper), read ? 1 : 0, st.windup, st.active ? 1 : 0, st.gone ? 1 : 0);
}

bool Joined() {
    return WaitGT("this client's join complete", 480, [] {
        return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
               coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
    });
}

void RunClient() {
    if (!Joined()) return;
    bool fresh = false;
    OnGT([&] {
        LogWorld("before");
        fresh = One(kTrigger) && Count(kBlood) == 0 && ShipFresh() && One(kStepper);
    });
    if (!fresh) {
        RV::Say(kTag, RV::Outcome::Invalid, "this client's world does not hold them unspent");
        return;
    }
    PS::Mark("client_ready");

    std::string text;
    if (!PS::AwaitText("blood", text, 2 * kStepSec)) return;
    if (!Seen(WaitGT("the skeleton's blood", kJudgeSec, [] { return Count(kBlood) == 1; }, true),
              "the host's blood skeleton left no blood here"))
        return;

    if (!PS::AwaitText("stepper", text, kStepSec)) return;
    ue_wrap::FVector at{};
    if (std::sscanf(text.c_str(), "%f %f %f", &at.X, &at.Y, &at.Z) != 3) return;
    bool walks = false;
    OnGT([&] {
        void* const mine = StepperAt(at);
        RunTrigger(mine);
        walks = Walking(mine);
    });
    PS::Mark("own", walks ? "-" : "ok");
    if (walks) {
        RV::Say(kTag, RV::Outcome::Fail, "this client's own stepper run was not refused");
        return;
    }
    if (!Seen(WaitGT("the stepper's walk", kJudgeSec, [&] { return Walking(StepperAt(at)); }, true),
              "the host's stepper walked and this one did not"))
        return;

    if (!PS::AwaitText("ship", text, kStepSec)) return;
    if (!Seen(WaitGT("the ship's wind-up", kJudgeSec, [] {
                  Roz::State st;
                  return Roz::Read(One(kShip), st) && (st.windup > 0.f || st.active);
              }, true),
              "the host's ship wound up and this one did not"))
        return;
    if (!PS::AwaitText("attack", text, kStepSec)) return;
    const bool gone = WaitGT("the ship's end", kGoneSec, [] {
        Roz::State st;
        return Roz::Read(One(kShip), st) && st.gone;
    }, true);
    OnGT([] { LogWorld("after"); });
    Seen(gone, "the host's ship attacked and this one did not vanish");
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (coop::config::ResolveEnum(coop::config_registry::rows::story_trigger_drill) == "look") {
        if (!harness::autotest::IsClientRole() || !Joined()) return 0;
        ::Sleep(15000);   // what the join sends has landed, and a run of the ship's would be over its wait
        OnGT([] { LogWorld("the later joiner's world"); });
        return 0;
    }
    if (!PS::Begin(kTag)) return 0;
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::story_trigger_drill
