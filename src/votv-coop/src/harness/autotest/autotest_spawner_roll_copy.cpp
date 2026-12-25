// harness/autotest/autotest_spawner_roll_copy.cpp -- TEST-ONLY: the spawner roll drill's copy arm.
//
// The host bears a night eye and keeps its own view on the ground, since an eye its owner looks at ten times turns
// angry. The client keeps its view on the copy and counts the copy's 1 s anger calls at which the copy's own
// isLooking() holds: a copy it never sees could not grow angry, so only a looked-at call counts. Until the 12th such
// call the copy must stay calm, keep its radiation still and stand as long as the owner's eye does. Its red arm is
// mirror_brain_red=eyer_C, which leaves the copy to decide for itself.

#include "harness/autotest.h"
#include "harness/autotest/peer_signal.h"
#include "spawner_roll_drill.h"  // co-located private header

#include "coop/creatures/owner_entity_sync.h"
#include "coop/dev/director/director.h"  // LookAt
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace harness::autotest::spawner_roll {
namespace {

namespace E = ue_wrap::engine;
namespace OE = coop::owner_entity_sync;
namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;

UE_FACT_FN(kRowAddAnger, "dev.spawner_roll_drill", L"eyer_C", L"addAnger", Declared);

constexpr int kWatchTag = 0x53524135;  // 'SRA5'
constexpr int kLookedWanted = 12;      // the eye turns angry at its tenth
constexpr ULONGLONG kCountMs = 90000;
// Straight down: an eye, 100 m off or more, is then far outside the 15 degrees its isLooking() asks for.
constexpr float kDownPitch = -85.f;

// The copy and the calls its anger timer made. Game thread.
ue_wrap::CachedObjRef g_copy;
int g_calls = 0;
int g_looked = 0;

R::BoolOffset g_isAngryOff{L"isAngry"};
R::InstanceOffset g_angerOff{L"anger"};
R::InstanceOffset g_radiationOff{L"comp_radiation"};

bool IsLooking(void* eye) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(eye), L"isLooking");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !ue_wrap::Call(eye, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

// Before the copy's addAnger runs. The gate lets a callback call into the engine, so isLooking() is asked here.
SG::Verdict OnAddAnger(const SG::Call& call) {
    if (!g_copy.Is(call.object)) return SG::Verdict::Run;
    ++g_calls;
    if (IsLooking(call.object)) ++g_looked;
    return SG::Verdict::Run;
}

// This player's view on the ground. Game thread.
void LookDown() {
    void* const pawn = LocalPawn();
    void* const ctrl = pawn ? E::GetController(pawn) : nullptr;
    if (ctrl) E::SetControlRotation(ctrl, {kDownPitch, E::GetControlRotation(ctrl).Yaw, 0.f});
}

enum class Copy : uint8_t { Calm, Gone, Angry, Anger, Radiates, Unread };

// One look at the copy: this player's view turned onto it, and what it has done. Game thread.
Copy LookAtCopy() {
    void* const copy = g_copy.Get();
    if (!copy) return Copy::Gone;
    void* const pawn = LocalPawn();
    void* const ctrl = pawn ? E::GetController(pawn) : nullptr;
    ue_wrap::FVector at{};
    if (ctrl && E::TryGetActorLocation(copy, at))
        E::SetControlRotation(ctrl, coop::director::LookAt(E::GetCameraLocation(), at));
    uint8_t* const bytes = static_cast<uint8_t*>(copy);
    int32_t angryOff = -1;
    uint8_t angryMask = 0;
    const int32_t angerOff = g_angerOff.Of(copy);
    const int32_t radiationOff = g_radiationOff.Of(copy);
    void* const radiation = radiationOff >= 0 ? *reinterpret_cast<void**>(bytes + radiationOff) : nullptr;
    if (!g_isAngryOff.Of(copy, angryOff, angryMask) || angerOff < 0 || !radiation) return Copy::Unread;
    if (bytes[angryOff] & angryMask) return Copy::Angry;
    if (*reinterpret_cast<const int32_t*>(bytes + angerOff) > 0) return Copy::Anger;
    if (E::IsComponentTickEnabled(radiation)) return Copy::Radiates;
    return Copy::Calm;
}

// What the copy had to keep and did not.
const char* Broken(Copy state) {
    switch (state) {
    case Copy::Angry: return "the copy does not turn angry";
    case Copy::Anger: return "the copy's anger stays at 0";
    default: return "the copy's radiation component does not tick";
    }
}

// The copy left this world: the owner answers whether its eye still stood when it was asked.
bool CopyGone() {
    PS::Mark("roll-a5-copy-gone");
    std::string stands;
    if (!AwaitPeer("roll-a5-owner-answer", stands)) return false;
    if (!stands.empty() && stands[0] == '1') {
        Check(false, "the copy stands while its owner's eye does");
        return false;
    }
    Invalid("the owner's eye ended first");
    return false;
}

bool JudgeCopy() {
    int slot = 0;
    uint16_t seq = 0;
    if (!AwaitEyes("roll-a5-eye", slot, seq)) return false;
    std::string unused;
    if (!WaitWorld("no copy of the owner's eye", 60, [&] {
            if (void* const a = OE::dev::MirrorActor(slot, seq)) g_copy.Set(a);
            return g_copy.Raw() != nullptr || PS::Peek("roll-a5-owner-gone", unused);
        }))
        return false;
    const ULONGLONG until = ::GetTickCount64() + kCountMs;
    for (;;) {
        if (Stopped()) return false;
        if (PS::Peek("roll-a5-owner-gone", unused)) {
            Invalid("the owner's eye ended first");
            return false;
        }
        Copy state = Copy::Calm;
        int calls = 0, looked = 0;
        OnGameThread([&] {
            state = LookAtCopy();
            calls = g_calls;
            looked = g_looked;
        });
        if (state == Copy::Gone) return CopyGone();
        if (state == Copy::Unread) {
            Invalid("the copy's anger or radiation component could not be read");
            return false;
        }
        if (state != Copy::Calm || looked >= kLookedWanted) {
            UE_LOGI("spawner-roll: the copy took %d anger calls, %d looked at", calls, looked);
            if (state != Copy::Calm) return Check(false, Broken(state));
            break;
        }
        if (::GetTickCount64() >= until) {
            Invalid("not %d looked-at anger calls within 90 s: %d calls came, %d looked at", kLookedWanted, calls,
                    looked);
            return false;
        }
        ::Sleep(100);
    }
    Check(true, "the copy of another player's eye stays calm under this player's look, through 12 looked-at calls");
    PS::Mark("roll-a5-done");
    return true;
}

bool ClientCopy() {
    if (!SG::WatchName(kRowAddAnger, kWatchTag, &OnAddAnger, nullptr)) {
        Invalid("the watch on eyer_C.addAnger was refused");
        return false;
    }
    const bool ok = JudgeCopy();
    SG::UnwatchName(kRowAddAnger, kWatchTag, &OnAddAnger, nullptr);
    return ok;
}

// The owner's part: the eye made, this view kept off it, and the client told when it ends.
bool HostCopy() {
    OnGameThread([] { LookDown(); });
    SetEyeNight();
    Roll eye;
    if (!OwnEye("roll-a5-eye", eye)) return false;
    const ULONGLONG until = ::GetTickCount64() + 240000;
    std::string unused;
    for (;;) {
        if (Stopped()) return false;
        if (PS::Peek("roll-a5-done", unused)) return true;
        // Asked before the eye is read: a copy the client saw go after the eye ended finds it ended here.
        const bool asked = PS::Peek("roll-a5-copy-gone", unused);
        bool stands = false;
        OnGameThread([&] {
            LookDown();
            stands = eye.actor.Alive();
        });
        if (!stands) {
            PS::Mark("roll-a5-owner-answer", "0");
            PS::Mark("roll-a5-owner-gone");
            return AwaitPeer("roll-a5-done");
        }
        if (asked) {
            PS::Mark("roll-a5-owner-answer", "1");
            return AwaitPeer("roll-a5-done");
        }
        if (::GetTickCount64() >= until) {
            Invalid("the client did not finish the copy arm within 240 s");
            return false;
        }
        ::Sleep(100);
    }
}

}  // namespace

bool CopyArm() { return IsClientRole() ? ClientCopy() : HostCopy(); }

}  // namespace harness::autotest::spawner_roll
