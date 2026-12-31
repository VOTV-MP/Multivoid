// ue_wrap/devices/drone.cpp -- see ue_wrap/devices/drone.h. Engine access for the delivery drone
// (Adrone_C). Offsets resolved from the live class via reflection (version-portable); the Alpha
// 0.9.0-n value is a logged fallback. The pose and the state bits are read from memory (the root
// component's relative transform, the dust component's bIsActive bit), writes go through
// ue_wrap::engine at the actor level: the drone flies by forces on its root sphere (`coll`, pushed by
// AddForce and AddTorqueInDegrees in its ReceiveTick), which carries the actor. Find() is the world
// singleton's drone_C.

#include "ue_wrap/devices/drone.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_attach.h"  // SetActorSimulatePhysics: the mirror's root sphere
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <cmath>
#include <cstdint>

namespace ue_wrap::drone {
namespace {

namespace R = reflection;
namespace E = engine;

std::atomic<bool> g_resolved{false};
void*   g_cls       = nullptr;  // drone_C UClass
int32_t g_activeOff = -1;       // Adrone_C::Active (Alpha 0.9.0-n: 0x0370, bool)
int32_t g_leaveAfter5minOff = -1; // Adrone_C::leaveAfter5min

constexpr int32_t kActiveOffFallback = 0x0370;

                               // (the project rule; IsLive(ptr) derefs the maybe-freed object itself)

// ---- FX mirroring -- resolved lazily (separate from the pose path) ----
bool    g_fxResolved   = false;
bool    g_fxTried      = false;  // one attempt once the class is loaded: what it misses stays missing
int32_t g_canTakeOffOff = -1;  // Adrone_C::canTakeOff @0x0500 (arrival edge)
int32_t g_dustOff       = -1;  // Adrone_C::eff_droneDust @0x0278 (UParticleSystemComponent*)
int32_t g_audioAlarmOff = -1;  // Adrone_C::audio_alarm  @0x0230 (UAudioComponent*)
int32_t g_lightAlarmOff = -1;       // Adrone_C::light_alarm @0x0240 (UPointLightComponent*) -- arrival signal light
void*   g_setFloatParamFn = nullptr;// UFXSystemComponent::SetFloatParameter(FName, float) -- dust intensity
void*   g_setVisFn        = nullptr;// USceneComponent::SetVisibility(bool, bool) -- the signal light
void*   g_getCompLocFn    = nullptr;// USceneComponent::K2_GetComponentLocation() -- host dust-anchor read
void*   g_setWorldLocFn   = nullptr;// USceneComponent::K2_SetWorldLocation(...) -- mirror dust-anchor pin
constexpr int32_t kCanTakeOffFallback = 0x0500;
constexpr int32_t kDustFallback       = 0x0278;
constexpr int32_t kAudioAlarmFallback = 0x0230;
constexpr int32_t kLightAlarmFallback = 0x0240;
// The blueprint's per-tick intensity formula: 'dust' = 1 - distance(trace start, the hit, or the
// trace end when nothing was hit) / 2000 -- a RateScale multiplier on both spawn modules, so its
// valid range is [0,1].
constexpr float kDustTraceLen = 2000.f;
// Interaction-gate fields: the client mirror must carry these so a PARKED drone is interactable,
// since the suppressed tick never sets them. canTakeOff@0x0500 IS the gate (true means parked);
// hasSack@0x0501 gates the action options (open-inv and drop-sack); container@0x04F8 is the
// inventory actor openPropInv opens, a keyed Aprop_C the prop pipeline already mirrors.
int32_t g_hasSackOff   = -1;   // Adrone_C::hasSack   @0x0501
int32_t g_containerOff = -1;   // Adrone_C::container @0x04F8 (Aprop_inventoryContainer_drone_C*)
constexpr int32_t kHasSackFallback   = 0x0501;
constexpr int32_t kContainerFallback = 0x04F8;

bool EnsureFxResolved() {
    if (g_fxResolved) return true;
    if (g_fxTried || !EnsureResolved() || !g_cls) return false;
    g_fxTried = true;
    g_canTakeOffOff = R::FindPropertyOffset(g_cls, L"canTakeOff");
    if (g_canTakeOffOff < 0) g_canTakeOffOff = kCanTakeOffFallback;
    g_dustOff = R::FindPropertyOffset(g_cls, L"eff_droneDust");
    if (g_dustOff < 0) g_dustOff = kDustFallback;
    g_audioAlarmOff = R::FindPropertyOffset(g_cls, L"audio_alarm");
    if (g_audioAlarmOff < 0) g_audioAlarmOff = kAudioAlarmFallback;
    g_lightAlarmOff = R::FindPropertyOffset(g_cls, L"light_alarm");
    if (g_lightAlarmOff < 0) g_lightAlarmOff = kLightAlarmFallback;
    g_hasSackOff = R::FindPropertyOffset(g_cls, L"hasSack");
    if (g_hasSackOff < 0) g_hasSackOff = kHasSackFallback;
    g_containerOff = R::FindPropertyOffset(g_cls, L"container");
    if (g_containerOff < 0) g_containerOff = kContainerFallback;
    // Best-effort FX-polish UFunctions (dust intensity + the signal light) -- not required for the
    // core mirror, so they don't gate g_fxResolved; logged if absent.
    // SetFloatParameter is declared on UFXSystemComponent (the PARENT of UParticleSystemComponent),
    // NOT on UParticleSystemComponent itself -- and FindFunction does NOT climb the super chain, so
    // it MUST be resolved on the owning class (the same gotcha as engine_widget's
    // SetVisibility->Widget). Resolving on ParticleSystemComponent returns
    // null -> the 'dust' param is never set -> the emitter stays at rate 0 -> NO dust (the bug).
    if (void* fxCls = R::FindClass(L"FXSystemComponent"))
        g_setFloatParamFn = R::FindFunction(fxCls, L"SetFloatParameter");
    if (void* scCls = R::FindClass(profile::name::SceneComponentClass)) {
        g_setVisFn      = R::FindFunction(scCls, profile::name::SetVisibilityFn);
        g_getCompLocFn  = R::FindFunction(scCls, L"K2_GetComponentLocation");
        g_setWorldLocFn = R::FindFunction(scCls, L"K2_SetWorldLocation");
    }
    if (!g_setFloatParamFn || !g_setVisFn || !g_getCompLocFn || !g_setWorldLocFn)
        UE_LOGW("drone: FX polish UFunctions partial (SetFloatParameter=%p SetVisibility=%p "
                "GetCompLoc=%p SetWorldLoc=%p) -- dust / signal light may be limited",
                g_setFloatParamFn, g_setVisFn, g_getCompLocFn, g_setWorldLocFn);
    g_fxResolved = true;
    UE_LOGI("drone: FX resolved canTakeOff@0x%04X eff_droneDust@0x%04X audio_alarm@0x%04X "
            "light_alarm@0x%04X hasSack@0x%04X container@0x%04X",
            g_canTakeOffOff, g_dustOff, g_audioAlarmOff, g_lightAlarmOff, g_hasSackOff, g_containerOff);
    return true;
}

void* ReadComp(void* drone, int32_t off) {
    if (!drone || off < 0) return nullptr;
    void* c = *reinterpret_cast<void**>(reinterpret_cast<char*>(drone) + off);
    return (c && R::IsLive(c)) ? c : nullptr;
}

}  // namespace

bool EnsureResolved() {
    if (g_resolved.load(std::memory_order_acquire)) return true;
    void* cls = object_index::ClassByName(L"drone_C");   // one lookup, loaded or not
    if (!cls) return false;  // not loaded yet -- caller retries

    int32_t activeOff = R::FindPropertyOffset(cls, L"Active");
    if (activeOff < 0) {
        UE_LOGW("drone: reflected Active offset not found -- using fallback 0x%04X", kActiveOffFallback);
        activeOff = kActiveOffFallback;
    }

    g_cls = cls;
    g_activeOff = activeOff;
    g_leaveAfter5minOff = R::FindPropertyOffset(cls, L"leaveAfter5min");
    if (g_leaveAfter5minOff < 0)
        UE_LOGW("drone: reflected leaveAfter5min offset not found -- the leave timer does not sync");
    g_resolved.store(true, std::memory_order_release);
    UE_LOGI("drone: resolved drone_C=%p Active@0x%04X", cls, activeOff);
    return true;
}

void* Find() {
    if (!EnsureResolved()) return nullptr;
    return world_singleton::Find(L"drone_C");   // the delivery drone, one of it
}

bool IsActive(void* drone) {
    if (!drone || g_activeOff < 0) return false;
    return *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(drone) + g_activeOff);
}

bool ReadLeaveAfter5min(void* drone, bool& out) {
    if (!drone || !EnsureResolved() || g_leaveAfter5minOff < 0) return false;
    out = *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(drone) + g_leaveAfter5minOff);
    return true;
}

bool WriteLeaveAfter5min(void* drone, bool value) {
    if (!drone || !EnsureResolved() || g_leaveAfter5minOff < 0) return false;
    *reinterpret_cast<bool*>(reinterpret_cast<char*>(drone) + g_leaveAfter5minOff) = value;
    return true;
}

bool ReadPose(void* drone, FVector& loc, FRotator& rot) {
    if (!drone) return false;
    if (E::TryGetRootPoseRaw(drone, loc, rot)) return true;
    return E::TryGetActorLocation(drone, loc) && E::TryGetActorRotation(drone, rot);
}

bool DriveMirror(void* drone, const FVector& loc, const FRotator& rot) {
    return drone && E::SetActorLocationAndRotation(drone, loc, rot);
}

namespace {
// The drone whose simulated root SuppressTick took out of the simulation, so RestoreTick gives that one its
// body back; a reloaded level's drone is a new object (its slot serial differs, even at the same address), frozen afresh.
CachedObjRef g_frozenDrone;
}  // namespace

bool SuppressTick(void* drone) {
    if (!drone) return false;
    // The read only says what to give back: a root that does not read answers "not simulating" too, so the freeze itself
    // (idempotent, and false for no primitive root or a call that did not run) is what says the body is out.
    const bool wasSimulating = E::IsActorRootSimulatingPhysics(drone);
    if (!E::SetActorSimulatePhysics(drone, false)) return false;   // nothing changed yet
    if (!E::SetActorTickEnabled(drone, false)) {                   // the flight integrator: the client drone is a mirror
        if (wasSimulating) E::SetActorSimulatePhysics(drone, true);
        return false;
    }
    if (wasSimulating) g_frozenDrone.Set(drone);  // the stream alone places it: RestoreTick gives this body back
    return true;
}

void RestoreTick(void* drone) {
    if (!drone) return;
    if (g_frozenDrone.Is(drone)) E::SetActorSimulatePhysics(drone, true);
    g_frozenDrone.Reset();
    E::SetActorTickEnabled(drone, true);
}

uint8_t ReadFxBits(void* drone) {
    if (!drone) return 0;
    uint8_t bits = 0;
    bool leaveAfter5min = false;
    if (ReadLeaveAfter5min(drone, leaveAfter5min) && leaveAfter5min) bits |= kFxLeaveAfter5min;
    if (!EnsureFxResolved()) return bits;
    bool dustOn = false;
    if (component_calls::IsActive(ReadComp(drone, g_dustOff), dustOn) && dustOn) bits |= kFxDust;
    auto rb = [drone](int32_t off) -> bool {
        return off >= 0 && *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(drone) + off);
    };
    if (rb(g_canTakeOffOff)) bits |= kFxArrived;   // parked/arrived -> the interaction gate
    if (rb(g_hasSackOff))    bits |= kFxHasSack;   // cargo aboard -> the action-option prerequisite
    return bits;
}

bool ReadDustAnchor(void* drone, FVector& out) {
    if (!drone || !EnsureFxResolved() || !g_getCompLocFn) return false;
    void* dust = ReadComp(drone, g_dustOff);
    if (!dust) return false;
    ParamFrame f(g_getCompLocFn);
    if (!f.valid() || !Call(dust, f)) return false;
    out = f.Get<FVector>(L"ReturnValue");
    return true;
}

void ApplyDustMirror(void* drone, bool on, const FVector& anchor) {
    if (!drone || !EnsureFxResolved()) return;
    void* dust = ReadComp(drone, g_dustOff);
    if (!dust) return;
    // 1. The blueprint's own edge form: SetActive(want, bReset=false) only when IsActive() != want.
    //    Load-bearing both ways -- it deactivates on leaving the ground AND re-arms the one-loop
    //    system after it self-completes mid-hover, which a latched rising-edge replay cannot do.
    bool dustOn = false;
    component_calls::IsActive(dust, dustOn);
    if (dustOn != on) component_calls::SetActive(dust, on, false);
    if (!on) return;
    // 2. Pin the component to the host's ground-trace hit. eff_droneDust is bAbsoluteLocation with
    //    NO relative offset, so unmoved it renders at WORLD ORIGIN and its fixed relative bounding
    //    box is frustum-culled, so the dust draws invisibly rather than not at all. Same call
    //    form as the
    //    blueprint: sweep=false, teleport=false. The blueprint VInterpTo's toward the hit; we do
    //    not, because the host streams its already-interpolated component location at 20 Hz.
    if (g_setWorldLocFn) {
        ParamFrame f(g_setWorldLocFn);
        if (f.valid()) {
            f.Set<FVector>(L"NewLocation", anchor);
            f.Set<bool>(L"bSweep", false);
            f.Set<bool>(L"bTeleport", false);
            Call(dust, f);
        }
    }
    // 3. The blueprint's intensity formula: 'dust' = 1 - distance(trace start, hit) / 2000, clamped
    //    to [0,1]. The FName is made on the first use.
    if (g_setFloatParamFn) {
        static const R::FName dustName = ue_wrap::fname_utils::StringToFName(L"dust");
        FVector loc{};   // unread: the dust keeps its last value
        if (E::TryGetActorLocation(drone, loc)) {
            const float dx = loc.X - anchor.X, dy = loc.Y - anchor.Y, dz = loc.Z - anchor.Z;
            float dustVal = 1.f - std::sqrt(dx * dx + dy * dy + dz * dz) / kDustTraceLen;
            if (dustVal < 0.f) dustVal = 0.f;
            if (dustVal > 1.f) dustVal = 1.f;
            ParamFrame f(g_setFloatParamFn);
            if (f.valid()) {
                f.SetRaw(L"ParameterName", &dustName, sizeof(dustName));
                f.Set<float>(L"Param", dustVal);
                Call(dust, f);
            }
        }
    }
}

void PlayArrivalCue(void* drone) {
    if (!drone || !EnsureFxResolved()) return;
    // audio_alarm.Activate(true) = the "items ready" ding. Fire-and-forget on the arrival edge.
    if (void* audio = ReadComp(drone, g_audioAlarmOff)) component_calls::Activate(audio);   // restart the cue from the top each arrival
}

void SetSignalLight(void* drone, bool on) {
    if (!drone || !EnsureFxResolved() || !g_setVisFn) return;
    // light_alarm is the visible arrival "signal" (the host blinks it; the mirror shows it steady
    // while the drone is parked-with-cargo, off otherwise -- the visual half of "items ready").
    if (void* light = ReadComp(drone, g_lightAlarmOff)) {
        ParamFrame f(g_setVisFn);
        if (!f.valid()) return;
        f.Set<bool>(L"bNewVisibility", on);
        f.Set<bool>(L"bPropagateToChildren", false);
        Call(light, f);
    }
}

void WriteGateFields(void* drone, bool canTakeOff, bool hasSack) {
    if (!drone || !EnsureFxResolved()) return;
    // The client's suppressed tick never sets these, so a parked mirror drone reads "in motion" +
    // shows no action options. Mirror the host's values so a parked drone is interactable (RE: the
    // actionOptionIndex gate is `IFNOT(canTakeOff) -> "drone is in motion"`; getActionOptions needs
    // hasSack for the open-inv/drop options to appear).
    if (g_canTakeOffOff >= 0)
        *reinterpret_cast<bool*>(reinterpret_cast<char*>(drone) + g_canTakeOffOff) = canTakeOff;
    if (g_hasSackOff >= 0)
        *reinterpret_cast<bool*>(reinterpret_cast<char*>(drone) + g_hasSackOff) = hasSack;
}

namespace {

// The drone's `sack` mesh, live, and SceneComponent's visibility functions (resolved once); null when it does not resolve.
void* SackMesh(void* drone, void*& setVis, void*& isVis) {
    static int32_t s_sackOff = -2;
    static void* s_setVis = nullptr;
    static void* s_isVis = nullptr;
    if (!drone) return nullptr;
    if (s_sackOff == -2) {
        s_sackOff = R::FindPropertyOffset(R::ClassOf(drone), L"sack");
        if (s_sackOff < 0) UE_LOGW("drone: drone_C has no `sack` property -- a copy's sack mesh is never shown or hidden");
    }
    if (!s_setVis || !s_isVis) {   // asked again while a class or function does not answer: the lookup is never latched null
        if (void* sc = R::FindClass(L"SceneComponent")) {
            s_setVis = R::FindFunction(sc, L"SetVisibility");
            s_isVis = R::FindFunction(sc, L"IsVisible");
        }
    }
    setVis = s_setVis;
    isVis = s_isVis;
    void* const sack = s_sackOff >= 0 ? *reinterpret_cast<void**>(reinterpret_cast<char*>(drone) + s_sackOff) : nullptr;
    return sack && R::IsLive(sack) ? sack : nullptr;
}

}  // namespace

bool IsSackVisible(void* drone, bool& visible) {
    void* setVis = nullptr;
    void* isVis = nullptr;
    void* const sack = SackMesh(drone, setVis, isVis);
    if (!sack || !isVis) return false;
    ue_wrap::ParamFrame q(isVis);
    if (!q.valid() || !ue_wrap::Call(sack, q)) return false;
    visible = q.Get<bool>(L"ReturnValue");
    return true;
}

bool SetSackVisible(void* drone, bool visible) {
    void* setVis = nullptr;
    void* isVis = nullptr;
    void* const sack = SackMesh(drone, setVis, isVis);
    if (!sack || !setVis) return false;
    bool now = false;
    if (IsSackVisible(drone, now) && now == visible) return true;
    ue_wrap::ParamFrame f(setVis);
    if (!f.valid() || !f.Set<bool>(L"bNewVisibility", visible) || !f.Set<bool>(L"bPropagateToChildren", false))
        return false;
    return ue_wrap::Call(sack, f);
}

namespace {

constexpr float kSackLostCm = 500.f;   // a take-off swings it a metre or so: past this the body was left behind

struct SwayParts {
    void* body = nullptr;
    void* hook = nullptr;
    char* anim = nullptr;
    int32_t offsetOff = -1, angleOff = -1;
};

bool SwayPartsOf(void* drone, SwayParts& p) {
    static int32_t s_body = -2, s_hook = -2, s_anim = -2, s_offset = -2, s_angle = -2;
    if (!drone) return false;
    if (s_body == -2) {
        void* const cls = R::ClassOf(drone);
        s_body = R::FindPropertyOffset(cls, L"sackPhys");
        s_hook = R::FindPropertyOffset(cls, L"sackConstraint");
        s_anim = R::FindPropertyOffset(cls, L"droneSackAnim");
        if (s_body < 0 || s_hook < 0 || s_anim < 0)
            UE_LOGW("drone: a part of the hanging sack is not on drone_C -- a copy's sack does not sway");
    }
    p.body = ReadComp(drone, s_body);
    p.hook = ReadComp(drone, s_hook);
    p.anim = static_cast<char*>(ReadComp(drone, s_anim));
    if (!p.body || !p.hook || !p.anim) return false;
    if (s_offset == -2) {
        s_offset = R::FindPropertyOffset(R::ClassOf(p.anim), L"offset");
        s_angle = R::FindPropertyOffset(R::ClassOf(p.anim), L"angle");
        if (s_offset < 0 || s_angle < 0) UE_LOGW("drone: the sack's animation has no offset or angle -- a copy's sack does not sway");
    }
    p.offsetOff = s_offset;
    p.angleOff = s_angle;
    return s_offset >= 0 && s_angle >= 0;
}

bool BodySway(const SwayParts& p, SackSway& out, FVector& hookAt, FRotator& hookRot) {
    FVector at;
    FRotator rot;
    if (!E::TryGetComponentLocation(p.body, at) || !E::TryGetComponentLocation(p.hook, hookAt) ||
        !E::TryGetComponentWorldRotation(p.body, rot) || !E::TryGetComponentWorldRotation(p.hook, hookRot))
        return false;
    out.offset = {at.X - hookAt.X, at.Y - hookAt.Y, at.Z - hookAt.Z};
    out.angle = rot.Yaw - hookRot.Yaw;
    return true;
}

}  // namespace

bool ReadSackBodySway(void* drone, SackSway& out) {
    SwayParts p;
    FVector hookAt;
    FRotator hookRot;
    return SwayPartsOf(drone, p) && BodySway(p, out, hookAt, hookRot);
}

bool ReadSackDrawnSway(void* drone, SackSway& out) {
    SwayParts p;
    if (!SwayPartsOf(drone, p)) return false;
    out.offset = *reinterpret_cast<const FVector*>(p.anim + p.offsetOff);
    out.angle = *reinterpret_cast<const float*>(p.anim + p.angleOff);
    return true;
}

bool DriveSackSway(void* drone) {
    SwayParts p;
    SackSway s;
    FVector hookAt;
    FRotator hookRot;
    if (!SwayPartsOf(drone, p) || !BodySway(p, s, hookAt, hookRot)) return false;
    if (s.offset.X * s.offset.X + s.offset.Y * s.offset.Y + s.offset.Z * s.offset.Z > kSackLostCm * kSackLostCm) {
        if (!E::SetComponentWorldLocationAndRotation(p.body, hookAt, hookRot)) return false;
        E::SetComponentLinearVelocity(p.body, 0.f, 0.f, 0.f);
        E::SetComponentAngularVelocity(p.body, 0.f, 0.f, 0.f);
        s = SackSway{};
    }
    *reinterpret_cast<FVector*>(p.anim + p.offsetOff) = s.offset;
    *reinterpret_cast<float*>(p.anim + p.angleOff) = s.angle;
    return true;
}

bool DropSack(void* drone) {
    void* const fn = drone ? R::FindDispatchFunctionCached(R::ClassOf(drone), L"dropSack") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(drone, f);
}

bool IsIdle(void* drone) {
    static R::InstanceOffset s_off{L"flyingType"};
    const int32_t off = drone ? s_off.Of(drone) : -1;
    return off >= 0 && *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(drone) + off) == -1;
}

bool CheckOrders(void* drone) {
    void* const fn = drone ? R::FindDispatchFunctionCached(R::ClassOf(drone), L"checkOrders") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(drone, f);
}

void RepointContainer(void* drone) {
    if (!drone || !EnsureFxResolved() || g_containerOff < 0) return;
    // openPropInv(container) reads the mirror drone's OWN container@0x04F8, which the suppressed tick
    // never populates. The container actor itself (Aprop_inventoryContainer_drone_C, keyed
    // 'droneContainer') is already mirrored by the prop pipeline -- find it + point the field at it so
    // the inventory opens. Idempotent: only writes when the field is null + the actor exists.
    void** slot = reinterpret_cast<void**>(reinterpret_cast<char*>(drone) + g_containerOff);
    if (*slot && R::IsLive(*slot)) return;  // already pointed at a live container
    if (void* c = R::FindObjectByClass(L"prop_inventoryContainer_drone_C")) {
        *slot = c;
        UE_LOGI("drone: repointed mirror container @0x%04X -> %p (prop-mirrored 'droneContainer')",
                g_containerOff, c);
    }
}

void* ContainerOf(void* drone) {
    if (!drone) return nullptr;
    EnsureFxResolved();   // sets the offset (its FX members are not needed here)
    if (g_containerOff < 0) return nullptr;
    void* const c = *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(drone) + g_containerOff);
    return c && R::IsLive(c) ? c : nullptr;
}

void* OfSellLocation(void* sellLocation) {
    static R::InstanceOffset s_droneOff{L"drone"};
    if (!sellLocation) return nullptr;
    const int32_t off = s_droneOff.Of(sellLocation);
    if (off < 0) return nullptr;
    void* const d = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(sellLocation) + off);
    return d && R::IsLive(d) ? d : nullptr;
}

}  // namespace ue_wrap::drone
