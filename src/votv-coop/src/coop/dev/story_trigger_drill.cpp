// coop/dev/story_trigger_drill.cpp -- see coop/dev/story_trigger_drill.h.

#include "coop/dev/story_trigger_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/story_trigger_sync.h"

#include "ue_wrap/actors/stepper.h"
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

namespace DM  = coop::dev::drill_marker;
namespace E   = ue_wrap::engine;
namespace PS  = harness::autotest::peer_signal;
namespace R   = ue_wrap::reflection;
namespace Roz = ue_wrap::roz_ship;
namespace RV  = coop::rig_verdict;
namespace WI  = ue_wrap::world_instances;

constexpr const char* kTag      = "story-trigger";
constexpr int         kStepSec  = 120;   // a bound on the other peer's step: INVALID only
constexpr int         kGoneSec  = 60;    // a bound on the ship's 3 s wait and whole attack: INVALID only
constexpr int         kLaterSec = 600;   // the host waits this long for a later joiner, with no verdict

// The words of the host's markers, each sent behind the cue its act caused.
constexpr uint8_t kBloodRan = 1, kStepperRan = 2, kShipRan = 3, kShipAttacked = 4, kLater = 5;

constexpr const wchar_t* kTrigger = L"trigger_bloodSkeleton_C";
constexpr const wchar_t* kSpawner = L"bloodSkeletonSpawner_C";   // the trigger's: it leaves the blood a frame on, and goes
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

// A stepper's name point, as the lane names it: its walk's first point, else where it stands.
bool NamePoint(void* stepper, ue_wrap::FVector& out) {
    return ue_wrap::stepper::PathStart(stepper, out) || E::TryGetActorLocation(stepper, out);
}

// The stepper named nearest `at`: the host's choice, found here.
void* StepperAt(const ue_wrap::FVector& at) {
    void* found[64];
    const int32_t n = WI::Find(kStepper, found, 64);
    void* best = nullptr;
    float bestSq = 0.f;
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector p{};
        if (!NamePoint(found[i], p)) continue;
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

// The client's word on one leg, each leg under its own name.
bool Judged(const char* leg) {
    std::string word;
    if (!PS::AwaitText(leg, word, kStepSec)) return false;
    if (word == "ok") return true;
    UE_LOGI("story-trigger-drill: HOST the client has judged");
    return false;
}

// HOST, on the game thread: the marker `word`, behind whatever the act just sent.
bool Marker(uint8_t word) {
    return DM::Send(harness::session_runtime::Session(), DM::Tag::kStoryTrigger, DM::WordToken(word));
}

// HOST: the act, then its marker. An act or a marker that did not run says INVALID.
template <class Act>
bool Acted(uint8_t word, const char* what, Act act) {
    bool ran = false;
    OnGT([&] { ran = act() && Marker(word); });
    if (!ran) RV::Say(kTag, RV::Outcome::Invalid, "the host's %s did not run", what);
    return ran;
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

    bool fresh = false;
    ue_wrap::FVector at{};
    void* stepper = nullptr;
    OnGT([&] {
        fresh = One(kTrigger) && Count(kBlood) == 0 && ShipFresh();
        stepper = One(kStepper);
        fresh = fresh && stepper && NamePoint(stepper, at);
    });
    if (!fresh) {
        RV::Say(kTag, RV::Outcome::Invalid, "the host's world does not hold the four unspent: the blood skeleton, a stepper, the ship");
        return;
    }
    if (!Acted(kBloodRan, "blood skeleton trigger", [] { return RunTrigger(One(kTrigger)); }) || !Judged("seen_blood")) return;

    char text[96];
    std::snprintf(text, sizeof(text), "%.0f %.0f %.0f", at.X, at.Y, at.Z);
    PS::Mark("stepper", text);
    std::string word;
    if (!PS::AwaitText("own", word, kStepSec)) return;
    if (word != "ok") {   // the client's own run, judged there
        UE_LOGI("story-trigger-drill: HOST the client has judged");
        return;
    }
    if (!Acted(kStepperRan, "stepper run", [&] { return RunTrigger(StepperAt(at)); }) || !Judged("seen_stepper")) return;
    if (!Acted(kShipRan, "ship trigger", [] { return RunTrigger(One(kShip)); }) || !Judged("seen_ship")) return;
    if (!Acted(kShipAttacked, "ship's sphere entry",
               [] { return Roz::CallSphereEntered(One(kShip), coop::players::Registry::Get().Local()); }) ||
        !Judged("seen_attack"))
        return;
    RV::Say(kTag, RV::Outcome::Pass,
            "the client has the skeleton's blood, its stepper walked for the host's run alone, its ship wound up and vanished");

    // A later joiner's `look` asks for its marker once its join is complete: behind what its world-ready sent.
    if (PS::WaitFor("a later joiner", kLaterSec, [&word] { return PS::Peek("look_ready", word); }, false))
        OnGT([] { Marker(kLater); });
}

// ---- the client ----

// Says `ok` or this client's FAIL to the host, under the leg's name.
bool Seen(const char* leg, bool ok, const char* what) {
    PS::Mark(leg, ok ? "ok" : "-");
    if (!ok) RV::Say(kTag, RV::Outcome::Fail, "on this client: %s", what);
    return ok;
}

// Waits for the host's marker `word`, behind the cue its act sent, and reads with `judge` on the game thread in the same
// task that finds it; `judge` answers false while what it reads is not settled. False when the marker never came.
template <class Judge>
bool AtMarker(uint8_t word, Judge judge) {
    return WaitGT("the host's marker", 2 * kStepSec, [&] {
        uint32_t value = 0;
        if (!DM::FindWord(DM::Tag::kStoryTrigger, word, value)) return false;
        ue_wrap::object_index::DrainAll();   // what the cue bore in this frame counts
        return judge();
    });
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

    bool ok = false;
    if (!AtMarker(kBloodRan, [&ok] {
            if (Count(kSpawner) != 0) return false;
            ok = Count(kBlood) == 1;
            return true;
        }) ||
        !Seen("seen_blood", ok, "the host's blood skeleton left no blood here"))
        return;

    std::string text;
    if (!PS::AwaitText("stepper", text, kStepSec)) return;
    ue_wrap::FVector at{};
    if (std::sscanf(text.c_str(), "%f %f %f", &at.X, &at.Y, &at.Z) != 3) return;
    bool ran = false, walks = false;
    OnGT([&] {
        void* const mine = StepperAt(at);
        ran = RunTrigger(mine);
        walks = Walking(mine);
    });
    if (!ran) {
        RV::Say(kTag, RV::Outcome::Invalid, "this client's own stepper run did not dispatch");
        return;
    }
    PS::Mark("own", walks ? "-" : "ok");
    if (walks) {
        RV::Say(kTag, RV::Outcome::Fail, "this client's own stepper run was not refused");
        return;
    }
    if (!AtMarker(kStepperRan, [&] {
            ok = Walking(StepperAt(at));
            return true;
        }) ||
        !Seen("seen_stepper", ok, "the host's stepper walked and this one did not"))
        return;

    if (!AtMarker(kShipRan, [&ok] {
            Roz::State st;
            ok = Roz::Read(One(kShip), st) && (st.windup > 0.f || st.active);
            return true;
        }) ||
        !Seen("seen_ship", ok, "the host's ship wound up and this one did not"))
        return;

    // The run's beginning is judged by order; its end is the game's own, and the bound says only INVALID.
    if (!AtMarker(kShipAttacked, [&ok] {
            ok = coop::story_trigger_sync::AttacksRunHere() > 0;
            return true;
        }))
        return;
    if (!ok) {
        Seen("seen_attack", false, "the host's ship attacked and this one never began to");
        return;
    }
    if (!WaitGT("the ship's end", kGoneSec, [] {
            Roz::State st;
            return Roz::Read(One(kShip), st) && st.gone;
        }))
        return;
    OnGT([] { LogWorld("after"); });
    Seen("seen_attack", true, "");
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    DM::Enable();
    if (coop::config::ResolveEnum(coop::config_registry::rows::story_trigger_drill) == "look") {
        if (!harness::autotest::IsClientRole() || !PS::Begin(kTag) || !Joined()) return 0;
        PS::Mark("look_ready");
        // The host's marker comes behind what its world-ready sent this joiner. Nothing is judged: a miss says no verdict.
        if (WaitGT("the host's marker", kLaterSec, [] {
                uint32_t value = 0;
                return DM::FindWord(DM::Tag::kStoryTrigger, kLater, value);
            }, true))
            OnGT([] { LogWorld("the later joiner's world"); });
        else
            UE_LOGI("story-trigger-drill: no marker for the later joiner");
        return 0;
    }
    if (!PS::Begin(kTag)) return 0;
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::story_trigger_drill
