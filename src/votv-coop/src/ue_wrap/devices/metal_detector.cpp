// ue_wrap/devices/metal_detector.cpp -- see ue_wrap/devices/metal_detector.h.

#include "ue_wrap/devices/metal_detector.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_audio_stream.h"

#include <cmath>
#include <cstdint>

namespace ue_wrap::metal_detector {
namespace {

namespace R = reflection;
namespace P = profile;

// The assets the detector's own graph loads (comp_metalDetector's init and checkRadius).
constexpr const wchar_t* kPulsePath = L"/Game/particles/eff_metalDetectorPulse.eff_metalDetectorPulse";
constexpr const wchar_t* kBeepPath = L"/Game/audio/effects/detectBeep.detectBeep";

// The game's constants: `maxt` is 2 with nothing found and lerp(1, 0.05, powr^4) otherwise (never over 1); the beep's volume
// is the init's SpawnSoundAttached 0.5, its pitch 0.8 with nothing found and lerp(1, 1.5, powr^2) otherwise.
constexpr float kNotFoundMaxt = 2.f;
constexpr float kFoundMaxtBelow = 1.99f;
constexpr float kBeepVolume = 0.5f;

// Each field's place on the component's class, kept while the class stays: the check runs four times a second.
R::InstanceOffset g_hitLoc{L"hitLoc"};
R::InstanceOffset g_hitNormal{L"hitNormal"};
R::InstanceOffset g_powr{L"powr"};
R::InstanceOffset g_maxt{L"maxt"};
R::BoolOffset g_active{L"active"};
R::InstanceOffset g_playerComp{L"comp_metalDetector"};
R::InstanceOffset g_audioFalloff{L"AttenuationSettings"};

template <class T>
const T* Field(void* obj, R::InstanceOffset& offset) {
    const int32_t off = offset.Of(obj);
    return off >= 0 ? reinterpret_cast<const T*>(static_cast<const char*>(obj) + off) : nullptr;
}

bool Finite(const FVector& v) { return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z); }

// An asset by its path, held by a pin once loaded so the collector never takes it between two checks (the tree's way to keep
// a loaded asset, engine_audio's attenuation). One that did not load is not asked for again (said once), so a missing asset
// costs one load for the run and no walk per beep.
struct Asset {
    CachedObjRef ref;
    GcPin pin;
    bool failed = false;
};

void* Resolve(Asset& a, const wchar_t* path) {
    if (void* const live = a.ref.Get()) return live;
    if (a.failed) return nullptr;
    void* const loaded = asset_load::LoadObjectByPath(path);
    if (!loaded) {
        a.failed = true;
        UE_LOGW("metal_detector: %ls did not load -- its effect or sound is not shown on this machine", path);
        return nullptr;
    }
    a.ref.Set(loaded);
    a.pin.Pin(loaded);   // refused when the game already roots it: then its owner keeps it
    return loaded;
}

Asset g_pulse, g_beep;

// The step a pulse stopped at, said once per step: a step that fails fails every check, four times a second.
enum PulseStep : uint8_t {
    kNoContext, kNotFinite, kNoAsset, kNoSpawnFn, kNoSetFloatFn, kSpawnCallFailed, kNoReturnProp, kSpawnedNothing,
    kSetFloatFrame, kSetFloatCallFailed, kPulseStepCount
};

bool PulseStopped(PulseStep step, const char* why) {
    static bool s_said[kPulseStepCount] = {};
    if (s_said[step]) return false;
    s_said[step] = true;
    UE_LOGW("metal_detector: ShowPulse stopped -- %s (said once for this step)", why);
    return false;
}

// The step a beep stopped at, said once per step: a step that fails fails every beep, up to twenty a second.
enum BeepStep : uint8_t { kBeepNoRoot, kBeepSpawnFailed, kBeepRestartFailed, kBeepStepCount };

bool BeepStopped(BeepStep step, const char* why, int detail) {
    static bool s_said[kBeepStepCount] = {};
    if (s_said[step]) return false;
    s_said[step] = true;
    UE_LOGW("metal_detector: PlayBeep stopped -- %s (said once for this step; detail %d)", why, detail);
    return false;
}

float Square(float v) { return v * v; }
float Clamp01(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }

}  // namespace

bool ReadCheck(void* comp, Check& out) {
    if (!comp) return false;
    int32_t activeOff = -1;
    uint8_t activeMask = 0;
    if (!g_active.Of(comp, activeOff, activeMask) || activeOff < 0 || activeMask == 0) return false;
    if ((*(static_cast<const uint8_t*>(comp) + activeOff) & activeMask) == 0) return false;
    const FVector* const hit = Field<FVector>(comp, g_hitLoc);
    const FVector* const normal = Field<FVector>(comp, g_hitNormal);
    const float* const powr = Field<float>(comp, g_powr);
    const float* const maxt = Field<float>(comp, g_maxt);
    if (!hit || !normal || !powr || !maxt) return false;
    Check c;
    c.found = *maxt < kFoundMaxtBelow;
    if (c.found) {
        if (!Finite(*hit) || !Finite(*normal) || !std::isfinite(*powr)) return false;
        c.hit = *hit;
        c.normal = *normal;
        c.powr = Clamp01(*powr);
    }
    out = c;
    return true;
}

void* PlayerComponent(void* player) {
    void* const* const slot = Field<void*>(player, g_playerComp);
    void* const comp = slot ? *slot : nullptr;
    return comp && R::IsLive(comp) ? comp : nullptr;
}

bool SetActive(void* comp, bool on) {
    void* const cls = comp ? R::ClassOf(comp) : nullptr;
    void* const fn = cls ? R::FindFunction(cls, L"activateDetector") : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<bool>(L"active", on) && Call(comp, f);
}

float BeepIntervalSeconds(float powr, bool found) {
    if (!found) return kNotFoundMaxt;
    const float k = Square(Square(Clamp01(powr)));
    return 1.f + (0.05f - 1.f) * k;
}

bool ShowPulse(void* worldContext, const FVector& at, const FVector& normal, float powr) {
    static void* s_gameplayStatics = nullptr;
    static void* s_spawn = nullptr;
    static void* s_setFloat = nullptr;
    static R::FName s_opacity{0, 0};
    static bool s_resolved = false;
    if (!worldContext) return PulseStopped(kNoContext, "the world context is null");
    if (!Finite(at) || !Finite(normal)) return PulseStopped(kNotFinite, "the hit or its normal is not finite");
    void* const tmpl = Resolve(g_pulse, kPulsePath);
    if (!tmpl) return PulseStopped(kNoAsset, "eff_metalDetectorPulse is not loaded");
    // Looked up once for the process, a miss included, and not again four times a second per remote holder
    // (each failed step says so once below).
    if (!s_resolved) {
        s_resolved = true;
        s_gameplayStatics = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
        if (void* const cls = s_gameplayStatics ? R::ClassOf(s_gameplayStatics) : nullptr)
            s_spawn = R::FindFunction(cls, L"SpawnEmitterAtLocation");
        // SetFloatParameter is declared on UFXSystemComponent, the parent of UParticleSystemComponent, and FindFunction does not
        // climb the super chain (drone.cpp resolves it the same way).
        if (void* const fx = R::FindClass(L"FXSystemComponent")) s_setFloat = R::FindFunction(fx, L"SetFloatParameter");
        s_opacity = fname_utils::StringToFName(L"opacity");
    }
    if (!s_spawn) return PulseStopped(kNoSpawnFn, "GameplayStatics::SpawnEmitterAtLocation does not resolve");
    if (!s_setFloat) return PulseStopped(kNoSetFloatFn, "FXSystemComponent::SetFloatParameter does not resolve");
    // Conv_VectorToRotator: the yaw of the normal's plane projection, the pitch of its rise over that.
    const FRotator rot{std::atan2(normal.Z, std::hypot(normal.X, normal.Y)) * 57.29578f, std::atan2(normal.Y, normal.X) * 57.29578f,
                       0.f};
    const FVector scale{1.f, 1.f, 1.f};
    ParamFrame f(s_spawn);
    f.Set<void*>(L"WorldContextObject", worldContext);
    f.Set<void*>(L"EmitterTemplate", tmpl);
    f.SetRaw(L"Location", &at, sizeof(at));
    f.SetRaw(L"Rotation", &rot, sizeof(rot));
    f.SetRaw(L"Scale", &scale, sizeof(scale));
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);
    f.Set<bool>(L"bAutoActivateSystem", true);
    if (!Call(s_gameplayStatics, f)) return PulseStopped(kSpawnCallFailed, "the SpawnEmitterAtLocation call did not run");
    // ParamFrame reads the return value at the offset the reflected function's own ReturnValue property gives.
    if (f.ParamOffset(L"ReturnValue") < 0) return PulseStopped(kNoReturnProp, "SpawnEmitterAtLocation has no ReturnValue property");
    void* const psc = f.Get<void*>(L"ReturnValue");
    if (!psc) return PulseStopped(kSpawnedNothing, "SpawnEmitterAtLocation returned no component");
    ParamFrame o(s_setFloat);
    if (!o.valid() || !o.Set<R::FName>(L"ParameterName", s_opacity) || !o.Set<float>(L"Param", 0.1f + 0.9f * Clamp01(powr)))
        return PulseStopped(kSetFloatFrame, "the SetFloatParameter frame does not take ParameterName and Param");
    if (!Call(psc, o)) return PulseStopped(kSetFloatCallFailed, "the SetFloatParameter call did not run");
    return true;
}

void Preload() {
    Resolve(g_pulse, kPulsePath);
    Resolve(g_beep, kBeepPath);
}

void* FalloffOf(void* audio) {
    void* const* const slot = audio ? Field<void*>(audio, g_audioFalloff) : nullptr;
    return slot ? *slot : nullptr;
}

bool PlayBeep(void* body, CachedObjRef& beeper, float powr, bool found, void* falloff) {
    if (!body) return false;
    void* const sound = Resolve(g_beep, kBeepPath);
    if (!sound) return false;
    const float pitch = found ? 1.f + 0.5f * Square(Clamp01(powr)) : 0.8f;
    // The game's own beep: one audio component, its pitch set and Activate(true) for each beep, which starts the sound over.
    // It is used while it sits on this body (a component spawned by SpawnSoundAttached is owned by the actor it attaches to);
    // one on another actor is dropped from `beeper` and a new one spawned.
    if (void* const comp = beeper.Get()) {
        if (R::OuterOf(comp) == body) {
            if (component_calls::SetPitchMultiplier(comp, pitch) && component_calls::Activate(comp)) return true;
            return BeepStopped(kBeepRestartFailed, "SetPitchMultiplier or Activate on the kept beep component did not run", 0);
        }
        beeper.Reset();
    }
    // The game's SpawnSoundAttached takes no attenuation asset and no concurrency, and does not stop the sound
    // with its owner (as init's call passes); the component stays after the sound ends, so the next beep
    // restarts it, and it goes with the body.
    void* const root = engine::RootComponentOf(body);
    if (!root) return BeepStopped(kBeepNoRoot, "the body has no root component to attach the beep to", 0);
    engine::SpawnSoundStage stage = engine::SpawnSoundStage::Spawned;
    void* const comp = engine::SpawnSoundAttached(sound, root, nullptr, kBeepVolume, pitch, false, false, &stage, falloff);
    if (!comp && falloff && stage == engine::SpawnSoundStage::ReturnedNull) return false;   // out of hearing
    if (!comp) return BeepStopped(kBeepSpawnFailed, "SpawnSoundAttached returned no component (detail: its spawn stage)", static_cast<int>(stage));
    beeper.Set(comp);
    return true;
}

}  // namespace ue_wrap::metal_detector
