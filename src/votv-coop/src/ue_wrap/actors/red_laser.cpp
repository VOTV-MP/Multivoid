// ue_wrap/actors/red_laser.cpp -- see ue_wrap/actors/red_laser.h.

#include "ue_wrap/actors/red_laser.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::red_laser {
namespace {

namespace R = reflection;

constexpr const wchar_t* kClass = L"doohickeyLazer_red_C";
constexpr int32_t kBeamEmitter = 3;  // the emitter of the beam system whose target shoot() sets

R::InstanceOffset g_reflections{L"reflections"};
R::InstanceOffset g_sound{L"audio"};
R::InstanceOffset g_beam{L"beam"};
R::InstanceOffset g_volume{L"volume"};
R::InstanceOffset g_pitch{L"pitch"};

template <class T>
bool ReadAt(void* obj, R::InstanceOffset& prop, T& out) {
    const int32_t off = obj ? prop.Of(obj) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

}  // namespace

bool IsLaser(void* obj) {
    static void* s_cls = nullptr;
    static uint64_t s_listing = 0;
    if (!obj) return false;
    // The class pointer is kept while the index lists the same class object under it; a class unloaded and loaded again
    // answers another listing id, and the name is asked again. Until the class loads, each call asks.
    if (!s_cls || object_index::ClassListingId(s_cls) != s_listing) {
        s_cls = object_index::ClassByName(kClass);
        s_listing = s_cls ? object_index::ClassListingId(s_cls) : 0;
    }
    if (!s_cls) return false;
    void* const cls = R::ClassOf(obj);
    return cls && R::IsDescendantOfAny(cls, &s_cls, 1);
}

bool FirstSegment(void* laser) {
    void* const cdo = laser ? R::DefaultObjectOf(R::ClassOf(laser)) : nullptr;
    int32_t now = 0, first = 0;
    return ReadAt(laser, g_reflections, now) && ReadAt(cdo, g_reflections, first) && now == first;
}

bool Show(void* worldContext, const FVector& from, const FVector& to) {
    void* const cls = item_spawn::LoadedClass(kClass);
    void* const cdo = cls ? R::DefaultObjectOf(cls) : nullptr;
    void* sound = nullptr;
    void* beam = nullptr;
    float volume = 0.f, pitch = 0.f;
    if (!ReadAt(cdo, g_sound, sound) || !ReadAt(cdo, g_beam, beam) || !ReadAt(cdo, g_volume, volume) ||
        !ReadAt(cdo, g_pitch, pitch) || !sound || !beam)
        return false;
    static CachedObjRef s_falloff;
    void* falloff = s_falloff.Get();
    if (!falloff) {
        falloff = asset_load::LoadObjectByPath(L"/Game/audio/misc/att_default.att_default");
        s_falloff.Set(falloff);
    }
    if (!worldContext || !falloff) return false;
    engine::PlaySoundAtLocation(worldContext, sound, from, falloff, volume, pitch);
    void* const emitter = creature_presenter::SpawnEffectAt(worldContext, beam, from, FRotator{}, FVector{1.f, 1.f, 1.f});
    ParamFrame f(emitter ? R::FindDispatchFunctionCached(R::ClassOf(emitter), L"SetBeamTargetPoint") : nullptr);
    return f.valid() && f.Set<int32_t>(L"EmitterIndex", kBeamEmitter) &&
           f.SetRaw(L"NewTargetPoint", &to, sizeof(to)) && f.Set<int32_t>(L"TargetIndex", 0) && Call(emitter, f);
}

}  // namespace ue_wrap::red_laser
