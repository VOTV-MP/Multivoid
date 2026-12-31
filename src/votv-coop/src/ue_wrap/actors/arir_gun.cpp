// ue_wrap/actors/arir_gun.cpp -- see ue_wrap/actors/arir_gun.h.

#include "ue_wrap/actors/arir_gun.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_timeline.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace ue_wrap::arir_gun {
namespace {

namespace R = reflection;

constexpr uint8_t kOpenAction = 4;       // the one action the gun's getActionOptions offers
constexpr float kLightReachCm = 2500.f;  // the line light's attenuation reaches this far past the beam's length
constexpr float kLightSource = 1.1f;     // the line light's source length against the beam's length

R::BoolOffset g_opened{L"opened"}, g_anim{L"anim"}, g_fired{L"fired"};
R::InstanceOffset g_reload{L"reload"}, g_gun{L"gun"}, g_light{L"len"}, g_arrow{L"l"}, g_particle{L"eff_arirGunBeam"},
    g_timeline{L"Timeline_0"};

bool IsA(void* actor, const wchar_t* name) {
    void* cls = actor ? R::ClassOf(actor) : nullptr;
    for (int hops = 0; cls && hops < 16; ++hops, cls = R::SuperStructOf(cls))
        if (R::NameEquals(R::NameOf(cls), name)) return true;
    return false;
}

void* Member(void* actor, R::InstanceOffset& off) {
    const int32_t o = off.Of(actor);
    if (o < 0) return nullptr;
    void* p = nullptr;
    std::memcpy(&p, static_cast<const uint8_t*>(actor) + o, sizeof(p));
    return p && R::IsLive(p) ? p : nullptr;
}

bool ReadBool(void* obj, R::BoolOffset& off, bool& out) {
    int32_t byte = -1;
    uint8_t mask = 0;
    if (!off.Of(obj, byte, mask)) return false;
    out = (static_cast<const uint8_t*>(obj)[byte] & mask) != 0;
    return true;
}

void CallFloat(void* obj, const wchar_t* fn, const wchar_t* param, float value) {
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(obj), fn));
    if (f.valid() && f.Set<float>(param, value)) Call(obj, f);
}

}  // namespace

bool IsGun(void* actor) { return IsA(actor, L"prop_arirGun_C"); }
bool IsBeam(void* actor) { return IsA(actor, L"arirGun_shoot_C"); }

bool ReadOpen(void* gun, bool& opened, bool& animating) {
    return IsGun(gun) && ReadBool(gun, g_opened, opened) && ReadBool(gun, g_anim, animating);
}

bool ReadFired(void* gun, bool& fired) { return IsGun(gun) && ReadBool(gun, g_fired, fired); }

bool SetFired(void* gun, bool fired) {
    int32_t byte = -1;
    uint8_t mask = 0;
    if (!IsGun(gun) || !g_fired.Of(gun, byte, mask)) return false;
    uint8_t& at = static_cast<uint8_t*>(gun)[byte];
    at = static_cast<uint8_t>(fired ? (at | mask) : (at & ~mask));
    return true;
}

bool ReadReload(void* gun, float& seconds) {
    const int32_t o = IsGun(gun) ? g_reload.Of(gun) : -1;
    if (o < 0) return false;
    std::memcpy(&seconds, static_cast<const uint8_t*>(gun) + o, sizeof(seconds));
    return true;
}

bool ToggleOpen(void* gun) {
    if (!IsGun(gun)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gun), L"actionOptionIndex"));
    return f.valid() && f.Set<uint8_t>(L"action", kOpenAction) && Call(gun, f);
}

bool AimAlong(void* gun, const FRotator& aim) {
    return IsGun(gun) && engine::SetActorRotation(gun, FRotator{-aim.Pitch, aim.Yaw + 180.f, 0.f});
}

bool Fire(void* gun) {
    if (!IsGun(gun)) return false;
    const int32_t reload = g_reload.Of(gun);
    if (reload < 0) return false;
    const float none = 0.f;
    std::memcpy(static_cast<uint8_t*>(gun) + reload, &none, sizeof(none));
    return component_calls::CallParamlessNamed(gun, L"fireBeam");
}

void* GunOf(void* beam) { return IsBeam(beam) ? Member(beam, g_gun) : nullptr; }

bool DrawLook(void* beam) {
    if (!IsBeam(beam)) return false;
    ParamFrame line(R::FindDispatchFunctionCached(R::ClassOf(beam), L"f"));
    if (!line.valid() || !Call(beam, line)) return false;
    const FVector start = line.Get<FVector>(L"ReturnValue");
    const FVector end = line.Get<FVector>(L"ReturnValue2");
    if (void* const particle = Member(beam, g_particle)) {
        ParamFrame target(R::FindDispatchFunctionCached(R::ClassOf(particle), L"SetBeamTargetPoint"));
        if (target.valid() && target.Set<int32_t>(L"EmitterIndex", 0) && target.Set<FVector>(L"NewTargetPoint", end) &&
            target.Set<int32_t>(L"TargetIndex", 0))
            Call(particle, target);
    }
    if (void* const light = Member(beam, g_light)) {
        const float dx = end.X - start.X, dy = end.Y - start.Y, dz = end.Z - start.Z;
        const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
        CallFloat(light, L"SetAttenuationRadius", L"NewRadius", length + kLightReachCm);
        FRotator along{};
        void* const arrow = Member(beam, g_arrow);
        if (arrow && engine::TryGetComponentWorldRotation(arrow, along)) engine::SetComponentWorldRotation(light, along);
        CallFloat(light, L"SetSourceLength", L"NewValue", length * kLightSource);
        ParamFrame middle(R::FindDispatchFunctionCached(R::ClassOf(light), L"K2_SetWorldLocation"));
        if (middle.valid() && middle.Set<FVector>(L"NewLocation", FVector{(start.X + end.X) / 2.f, (start.Y + end.Y) / 2.f,
                                                                          (start.Z + end.Z) / 2.f}))
            Call(light, middle);
    }
    engine_timeline::PlayFromStart(Member(beam, g_timeline));
    return true;
}

}  // namespace ue_wrap::arir_gun
