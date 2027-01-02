// coop/dev/director/aimed_grab.cpp -- see coop/dev/director/aimed_grab.h.

#include "coop/dev/director/aimed_grab.h"

#include "coop/dev/director/director.h"    // LookAt
#include "coop/dev/director/input_stub.h"  // the use key's two events

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace coop::director {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr int   kAimTicksPerPose = 6;   // the trace runs on the player's own tick: hold each pose
constexpr int   kAimFanHalf      = 5;   // an 11 x 11 fan of 3 degrees round the prop
constexpr float kAimFanStepDeg   = 3.f;
constexpr int   kGrabVerifyTicks = 30;
constexpr size_t  kSightPoses  = 5;     // by sight: the poses tried from one place
constexpr float   kPastCm      = 50.f;  // a sight sweep goes this far past the prop's centre
constexpr uint8_t kLookChannel = 0;     // TraceTypeQuery1, which mainPlayer_C::LookAtFunction traces,
constexpr float   kLookCm      = 2.f;   // with a sphere of this radius

InputStub g_usePress{L"InpActEvt_use_K2Node_InputActionEvent_41"};
InputStub g_useRelease{L"InpActEvt_use_K2Node_InputActionEvent_42"};

// The aim fan, nearest pose first: the prop's centre, then offsets of growing size.
const std::vector<std::pair<int, int>>& AimFan() {
    static const std::vector<std::pair<int, int>> fan = [] {
        std::vector<std::pair<int, int>> v;
        for (int p = -kAimFanHalf; p <= kAimFanHalf; ++p)
            for (int y = -kAimFanHalf; y <= kAimFanHalf; ++y) v.emplace_back(p, y);
        std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) {
            return a.first * a.first + a.second * a.second < b.first * b.first + b.second * b.second;
        });
        return v;
    }();
    return fan;
}

// The aim of a prop that names its body: pass 0 the actor's own location, pass 1 the centre of the body component's
// bounds (USceneComponent::Bounds, an FBoxSphereBounds whose origin is its first member).
bool AimAtBody(void* prop, void* body, int pass, ue_wrap::FVector& out) {
    if (pass == 0) return E::TryGetActorLocation(prop, out);
    const int32_t off = R::FindPropertyOffset(R::ClassOf(body), L"Bounds");
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(body) + off, sizeof(out));
    return true;
}

// The fan's poses, nearest first and `most` at most, at which the look's own sphere, swept from `eye`, strikes `prop` before
// anything else. The game's look has a wider sphere for physics bodies behind this one and a reach of its own, so it can take
// a prop where this says no, and miss one too far off.
std::vector<int> PosesInSight(void* player, const ue_wrap::FVector& eye, void* prop, size_t most) {
    std::vector<int> seen;
    ue_wrap::FVector centre{}, extent{};
    if (!E::GetActorBounds(prop, /*onlyColliding=*/true, centre, extent) && !E::TryGetActorLocation(prop, centre)) return seen;
    const float dx = centre.X - eye.X, dy = centre.Y - eye.Y, dz = centre.Z - eye.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz) + kPastCm;
    const ue_wrap::FRotator at = LookAt(eye, centre);
    const auto& fan = AimFan();
    for (size_t i = 0; i < fan.size() && seen.size() < most; ++i) {
        const float p = (at.Pitch + kAimFanStepDeg * static_cast<float>(fan[i].first)) * 0.01745329f;
        const float y = (at.Yaw + kAimFanStepDeg * static_cast<float>(fan[i].second)) * 0.01745329f;
        const ue_wrap::FVector end{eye.X + len * std::cos(p) * std::cos(y), eye.Y + len * std::cos(p) * std::sin(y),
                                   eye.Z + len * std::sin(p)};
        ue_wrap::trace::Hit hit{};
        if (ue_wrap::trace::SphereHitChannel(player, eye, end, kLookCm, kLookChannel, nullptr, 0, &hit) && hit.blocked &&
            hit.actor == prop)
            seen.push_back(static_cast<int>(i));
    }
    return seen;
}

}  // namespace

bool InSight(void* player, const ue_wrap::FVector& eye, void* prop) { return !PosesInSight(player, eye, prop, 1).empty(); }

void* Grabbing(void* player) {
    E::MainPlayerGrabState gs{};
    return E::ReadMainPlayerGrabState(player, gs) ? gs.grabbingActor : nullptr;
}

bool CallWithPlayer(void* obj, const wchar_t* fnName, void* player) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(obj), fnName);
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"player", player) && ue_wrap::Call(obj, f);
}

bool CallOnPlayer(void* player, const wchar_t* fnName) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(player), fnName);
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(player, f);
}

bool ThrowGrabbed(void* player, void* item, Throw& out, const char*& why) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(player), L"grabbing_component");
    void* comp = nullptr;
    if (off >= 0) comp = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(player) + off);
    if (!comp || !R::IsLive(comp) || !E::GetComponentCenterOfMass(comp, out.from)) {
        why = "the grab's component or its centre of mass does not read";
        return false;
    }
    void* traceFn = R::FindDispatchFunctionCached(R::ClassOf(player), L"traceThrow");
    ue_wrap::ParamFrame trace(traceFn);
    if (!traceFn || !trace.valid() || !trace.Set<bool>(L"debug", false) ||
        !trace.Set<ue_wrap::FVector>(L"weaponLocation", out.from) ||
        !trace.Set<ue_wrap::FVector>(L"cameraLocation", out.from) || !ue_wrap::Call(player, trace) ||
        !trace.GetRaw(L"velocity_fromCamera", &out.velocity, sizeof(out.velocity))) {
        why = "traceThrow did not run or its velocity_fromCamera does not read";
        return false;
    }
    void* shitFn = R::FindDispatchFunctionCached(R::ClassOf(player), L"throwShit");
    ue_wrap::ParamFrame shit(shitFn);
    if (!shitFn || !shit.valid() || !shit.Set<void*>(L"InputPin", comp) ||
        !shit.Set<ue_wrap::FVector>(L"NewVel", out.velocity) || !ue_wrap::Call(player, shit)) {
        why = "throwShit did not run";
        return false;
    }
    out.thrownCalled = CallWithPlayer(item, L"thrown", player);
    if (!CallOnPlayer(player, L"dropGrabObject")) {
        why = "dropGrabObject did not run";
        return false;
    }
    return true;
}

GrabState AimedGrab::TickUseKey(void* player, void* prop) {
    const int t = grabTicks_++;
    if (t <= 1) {
        if (PressInputEvent(player, t == 0 ? g_usePress : g_useRelease)) return GrabState::Working;
        why_ = "the use key's event did not run";
        return GrabState::Failed;
    }
    if (Grabbing(player) == prop) return GrabState::Grabbed;
    if (t <= kGrabVerifyTicks) return GrabState::Working;
    if (!pressedAgain_) {
        pressedAgain_ = true;
        grabTicks_ = 0;
        return GrabState::Working;
    }
    why_ = "the use key did not put the prop in the hand";
    return GrabState::Failed;
}

GrabState AimedGrab::Tick() {
    void* player = player_.Get();
    void* prop = prop_.Get();
    if (!player || !prop) {
        why_ = "the player or the prop died before the grab";
        return GrabState::Failed;
    }
    ++ticks_;
    if (!aimed_) {
        void* const only = only_.Get();
        if (E::ReadMainPlayerHitActor(player) == prop && (!only || E::ReadMainPlayerHitComponent(player) == only)) {
            aimed_ = true;
            return GrabState::Working;
        }
        if (ticks_ % kAimTicksPerPose != 1) return GrabState::Working;
        if (poses_ == 1) {  // the first pose has had its ticks: the trace's answer to the aim at the centre
            void* const hitActor = E::ReadMainPlayerHitActor(player);
            void* const hitComp = E::ReadMainPlayerHitComponent(player);
            firstActor_ = hitActor ? R::ClassNameOf(hitActor) : L"none";
            firstComp_ = hitComp ? R::ClassNameOf(hitComp) : L"none";
        }
        const auto& fan = AimFan();
        if (bySight_ && !looked_) {
            looked_ = true;
            seen_ = PosesInSight(player, E::GetCameraLocation(), prop, kSightPoses);
        }
        const int poses = static_cast<int>(bySight_ ? seen_.size() : fan.size());
        if (poses_ >= poses && !bySight_ && body_.Get() && pass_ == 0) {
            pass_ = 1;   // the actor's location found no aim: the second fan aims at the body's bounds centre
            poses_ = 0;
            ticks_ = 0;
            firstActor_.clear();
            firstComp_.clear();
            return GrabState::Working;
        }
        if (poses_ >= poses) {
            why_ = "no aim the player's trace would take";
            noAim_ = true;
            if (poses == 0) {
                const ue_wrap::FVector eye = E::GetCameraLocation();
                UE_LOGI("aimed_grab: the prop is not in sight from the camera at (%.0f, %.0f, %.0f), the view stays", eye.X,
                        eye.Y, eye.Z);
                return GrabState::Failed;
            }
            // Said once, so the cause is read and not guessed: where the camera is, where it aimed, and what the trace struck
            // (actor and component) at the first aim, straight at the prop, and last, out at the fan's edge.
            ue_wrap::FVector cam = E::GetCameraLocation(), centre{}, extent{};
            E::GetActorBounds(prop, /*onlyColliding=*/true, centre, extent);
            void* const hitActor = E::ReadMainPlayerHitActor(player);
            void* const hitComp = E::ReadMainPlayerHitComponent(player);
            const float dx = centre.X - cam.X, dy = centre.Y - cam.Y, dz = centre.Z - cam.Z;
            UE_LOGW("aimed_grab: no aim took the prop after %d poses (aim pass %d) -- camera (%.0f, %.0f, %.0f), the prop's bounds centre "
                    "(%.0f, %.0f, %.0f) extent (%.0f, %.0f, %.0f) %.0f uu away, the first aim, at its centre, struck actor %ls "
                    "component %ls, the last trace hit actor %ls (%p) component %ls (%p)",
                    poses_, pass_, cam.X, cam.Y, cam.Z, centre.X, centre.Y, centre.Z, extent.X, extent.Y, extent.Z,
                    std::sqrt(dx * dx + dy * dy + dz * dz), firstActor_.c_str(), firstComp_.c_str(),
                    hitActor ? R::ClassNameOf(hitActor).c_str() : L"none", hitActor,
                    hitComp ? R::ClassNameOf(hitComp).c_str() : L"none", hitComp);
            return GrabState::Failed;
        }
        // The bounds' centre: a lying prop's origin can sit at the floor's surface.
        ue_wrap::FVector centre{}, extent{};
        if (void* const body = body_.Get()) {
            // A prop whose bounds take in a component left elsewhere names its own body (a glowstick's hook stays at the
            // world origin until it sticks): the first fan aims at the actor's location, and where that finds no aim
            // (the origin sits on the floor) the second aims at the body's own bounds centre.
            if (!AimAtBody(prop, body, pass_, centre)) {
                why_ = "the prop's body has no location or bounds to aim at";
                return GrabState::Failed;
            }
        } else if (!E::GetActorBounds(prop, /*onlyColliding=*/true, centre, extent) && !E::TryGetActorLocation(prop, centre)) {
            why_ = "the prop has neither bounds nor a location to aim at";
            return GrabState::Failed;
        }
        ue_wrap::FRotator r = LookAt(E::GetCameraLocation(), centre);
        const auto& pose = fan[bySight_ ? seen_[poses_] : poses_];
        r.Pitch += kAimFanStepDeg * static_cast<float>(pose.first);
        r.Yaw   += kAimFanStepDeg * static_cast<float>(pose.second);
        E::SetControlRotation(E::GetController(player), r);
        ++poses_;
        return GrabState::Working;
    }
    if (holdAtAim_) return GrabState::Working;
    if (useKey_) return TickUseKey(player, prop);
    if (grabTicks_++ == 0) {
        // The use key's release on an aimed prop with an empty hand, in its order.
        chainPre_ = CallWithPlayer(prop, L"playerGrabbed_pre", player);
        if (void* useFn = R::FindDispatchFunctionCached(R::ClassOf(player), L"useAction")) {
            ue_wrap::ParamFrame f(useFn);
            chainUse_ = f.valid() && f.Set<bool>(L"sec", false) && ue_wrap::Call(player, f);
        }
        chainPost_ = CallWithPlayer(prop, L"playerGrabbed", player);
        return GrabState::Working;
    }
    if (Grabbing(player) == prop) return GrabState::Grabbed;
    if (grabTicks_ > kGrabVerifyTicks) {
        why_ = "the grab chain did not put the prop in the hand";
        return GrabState::Failed;
    }
    return GrabState::Working;
}

}  // namespace coop::director
