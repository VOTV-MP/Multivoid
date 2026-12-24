// ue_wrap/engine/creature_presenter.cpp -- see ue_wrap/engine/creature_presenter.h.

#include "ue_wrap/engine/creature_presenter.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_component.h"  // PlayAudioComponent, SetComponentRelativeLocation

#include <cstdint>

namespace ue_wrap::creature_presenter {
namespace {

namespace R = reflection;
namespace P = profile;
namespace CC = component_calls;

// An engine class by its short name, asked again while it does not resolve.
struct Class {
    const wchar_t* name;
    void* cls = nullptr;
    void* Get() {
        if (!cls) cls = R::FindClass(name);
        return cls;
    }
};

Class g_audio{L"AudioComponent"};
Class g_particle{L"ParticleSystemComponent"};
Class g_mesh{L"SkeletalMeshComponent"};

bool IsA(void* object, Class& kind) {
    void* base = kind.Get();
    return object && base && R::IsDescendantOfAny(R::ClassOf(object), &base, 1, 32);
}

// A static function of an engine library with the default object it is called on, resolved once.
struct Static {
    const wchar_t* cls;
    const wchar_t* name;
    void* self = nullptr;
    void* fn = nullptr;
    bool Ready() {
        if (fn && self) return true;
        void* const found = R::FindClass(cls);
        if (!found) return false;
        if (!self) self = object_index::DefaultObjectOf(found);
        if (!fn) fn = R::FindFunction(found, name);
        return fn && self;
    }
};

Static g_emitter{P::name::GameplayStaticsClass, L"SpawnEmitterAtLocation"};
Static g_montage{L"PlayMontageCallbackProxy", L"CreateProxyObjectForPlayMontage"};

R::InstanceOffset g_sound{L"Sound"};

// Where a montage keeps its sections: FCompositeSection is a native struct, so one layout for the process, resolved at
// the first montage asked.
struct SectionLayout {
    int32_t array = -1;
    int32_t stride = 0;
    int32_t name = -1;
};
SectionLayout g_sections;

bool SectionsOf(void* montage, const uint8_t*& data, int32_t& num) {
    if (!montage) return false;
    if (g_sections.stride <= 0) {
        void* const cls = R::ClassOf(montage);
        void* const element = R::PropertyArrayInnerStruct(cls, L"CompositeSections");
        if (!element) return false;
        SectionLayout found;
        found.array = R::FindPropertyOffset(cls, L"CompositeSections");
        found.name = R::FindPropertyOffset(element, L"SectionName");
        found.stride = R::StructSize(element);
        if (found.array < 0 || found.name < 0 || found.stride <= 0) return false;
        g_sections = found;
    }
    struct Array {
        const uint8_t* data;
        int32_t num;
        int32_t max;
    };
    const Array& sections = *reinterpret_cast<const Array*>(static_cast<const uint8_t*>(montage) + g_sections.array);
    if (sections.num < 0 || sections.num > 1024 || (sections.num > 0 && !sections.data)) return false;
    data = sections.data;
    num = sections.num;
    return true;
}

}  // namespace

bool IsAudioComponent(void* component) { return IsA(component, g_audio); }
bool IsParticleComponent(void* component) { return IsA(component, g_particle); }
bool IsMeshComponent(void* component) { return IsA(component, g_mesh); }

void* AudioSound(void* component) {
    if (!component) return nullptr;
    const int32_t off = g_sound.Of(component);
    if (off < 0) return nullptr;
    return *reinterpret_cast<void**>(static_cast<uint8_t*>(component) + off);
}

int MontageSections(void* montage) {
    const uint8_t* data = nullptr;
    int32_t num = 0;
    return SectionsOf(montage, data, num) ? num : -1;
}

R::FName MontageSectionName(void* montage, int section) {
    const uint8_t* data = nullptr;
    int32_t num = 0;
    if (!SectionsOf(montage, data, num) || section < 0 || section >= num) return R::FName{};
    return *reinterpret_cast<const R::FName*>(data + static_cast<size_t>(section) * g_sections.stride +
                                              g_sections.name);
}

bool PlayMontage(void* mesh, void* montage, float rate, float position, R::FName section) {
    if (!mesh || !montage || !g_montage.Ready()) return false;
    ParamFrame f(g_montage.fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"InSkeletalMeshComponent", mesh);
    f.Set<void*>(L"MontageToPlay", montage);
    f.Set<float>(L"PlayRate", rate);
    f.Set<float>(L"StartingPosition", position);
    f.Set<R::FName>(L"StartingSection", section);
    return Call(g_montage.self, f);
}

bool SpawnEffectAt(void* worldContext, void* effect, const FVector& place, const FRotator& turn, const FVector& scale) {
    if (!worldContext || !effect || !g_emitter.Ready()) return false;
    ParamFrame f(g_emitter.fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", worldContext);
    f.Set<void*>(L"EmitterTemplate", effect);
    f.SetRaw(L"Location", &place, sizeof(place));
    f.SetRaw(L"Rotation", &turn, sizeof(turn));
    f.SetRaw(L"Scale", &scale, sizeof(scale));
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);
    f.Set<bool>(L"bAutoActivateSystem", true);
    return Call(g_emitter.self, f) && f.Get<void*>(L"ReturnValue") != nullptr;
}

bool PlayAudio(void* component, void* sound, float volume, float pitch, bool restart) {
    if (!component) return false;
    // SetSound restarts a playing component, so it is asked only for another sound than the one held.
    if (sound && AudioSound(component) != sound && !CC::SetSound(component, sound)) return false;
    if (!CC::SetVolumeMultiplier(component, volume) || !CC::SetPitchMultiplier(component, pitch)) return false;
    return restart ? engine::PlayAudioComponent(component) : CC::Activate(component, /*reset=*/false);
}

bool StopAudio(void* component) { return component && CC::CallParamlessNamed(component, L"Stop"); }

bool Burst(void* component, const FVector& relative, bool restart) {
    return component && engine::SetComponentRelativeLocation(component, relative) && CC::Activate(component, restart);
}

}  // namespace ue_wrap::creature_presenter
