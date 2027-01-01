// ue_wrap/engine/creature_presenter.cpp -- see ue_wrap/engine/creature_presenter.h.

#include "ue_wrap/engine/creature_presenter.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_anim.h"       // AnimInstanceOf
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
Class g_scene{L"SceneComponent"};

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
        if (!self) self = R::DefaultObjectOf(found);
        if (!fn) fn = R::FindFunction(found, name);
        return fn && self;
    }
};

Static g_emitter{P::name::GameplayStaticsClass, L"SpawnEmitterAtLocation"};
Static g_montage{L"PlayMontageCallbackProxy", L"CreateProxyObjectForPlayMontage"};

// The members a show reads, per component class, since a property is found by rendering names: once per class, so a
// repeated read renders nothing.
struct Members {
    void* cls = nullptr;
    int32_t sound = -1, effect = -1, volume = -1, pitch = -1;
};
Members g_members[32];

const Members& MembersOf(void* component) {
    static const Members s_none;
    void* const cls = component ? R::ClassOf(component) : nullptr;
    if (!cls) return s_none;
    for (Members& m : g_members) {
        if (m.cls == cls) return m;
        if (!m.cls) {
            m = {cls, R::FindPropertyOffset(cls, L"Sound"), R::FindPropertyOffset(cls, L"Template"),
                 R::FindPropertyOffset(cls, L"VolumeMultiplier"), R::FindPropertyOffset(cls, L"PitchMultiplier")};
            return m;
        }
    }
    return s_none;
}

template <class V>
V Member(void* object, int32_t off, V fallback) {
    return object && off >= 0 ? *reinterpret_cast<V*>(static_cast<uint8_t*>(object) + off) : fallback;
}

// Where a sound class keeps its length and its loop bit.
struct SoundMembers {
    void* cls = nullptr;
    int32_t duration = -1, looping = -1;
    uint8_t loopingMask = 0;
};
SoundMembers g_soundMembers[16];

constexpr float kEndless = 9999.f;  // INDEFINITELY_LOOPING_DURATION is 10000
constexpr int kMaxWalk = 64;        // sections one walk passes: chains that go round never end it by themselves

// A function of the anim instance class, resolved once.
struct AnimFn {
    const wchar_t* name;
    void* fn = nullptr;
    void* Get() {
        if (!fn) {
            if (void* const cls = R::FindClass(L"AnimInstance")) fn = R::FindFunction(cls, name);
        }
        return fn;
    }
};
AnimFn g_current{L"GetCurrentActiveMontage"};
AnimFn g_position{L"Montage_GetPosition"};
AnimFn g_rate{L"Montage_GetPlayRate"};
AnimFn g_section{L"Montage_GetCurrentSection"};

// `fn` of the anim instance, asked about `montage`.
template <class V>
bool AskMontage(void* anim, AnimFn& fn, void* montage, V& out) {
    if (!fn.Get()) return false;
    ParamFrame f(fn.fn);
    if (!f.valid() || !f.Set<void*>(L"Montage", montage) || !Call(anim, f)) return false;
    out = f.Get<V>(L"ReturnValue");
    return true;
}

// Where a montage keeps its sections: FCompositeSection is a native struct, so one layout for the process, resolved at
// the first montage asked.
struct SectionLayout {
    int32_t array = -1;
    int32_t stride = 0;
    int32_t name = -1;
    int32_t next = -1;
    int32_t start = -1;  // LinkValue, of the struct FCompositeSection derives from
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
        found.next = R::FindPropertyOffset(element, L"NextSectionName");
        found.start = R::FindPropertyOffset(element, L"LinkValue");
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

// The member at `off` of section `section`; false outside the sections or when the member does not read.
template <class V>
bool SectionMember(void* montage, int section, int32_t SectionLayout::*off, V& out) {
    const uint8_t* data = nullptr;
    int32_t num = 0;
    if (!SectionsOf(montage, data, num) || section < 0 || section >= num || g_sections.*off < 0) return false;
    out = *reinterpret_cast<const V*>(data + static_cast<size_t>(section) * g_sections.stride + g_sections.*off);
    return true;
}

}  // namespace

bool IsAudioComponent(void* component) { return IsA(component, g_audio); }
bool IsParticleComponent(void* component) { return IsA(component, g_particle); }
bool IsMeshComponent(void* component) { return IsA(component, g_mesh); }
bool IsSceneComponent(void* component) { return IsA(component, g_scene); }

void* AudioSound(void* component) { return Member<void*>(component, MembersOf(component).sound, nullptr); }
float AudioVolume(void* component) { return Member<float>(component, MembersOf(component).volume, -1.f); }
float AudioPitch(void* component) { return Member<float>(component, MembersOf(component).pitch, -1.f); }
void* ParticleTemplate(void* component) { return Member<void*>(component, MembersOf(component).effect, nullptr); }

void ReadSound(void* sound, float& duration, bool& looping) {
    duration = -1.f;
    looping = false;
    void* const cls = sound ? R::ClassOf(sound) : nullptr;
    if (!cls) return;
    const SoundMembers* found = nullptr;
    for (SoundMembers& m : g_soundMembers) {
        if (m.cls && m.cls != cls) continue;
        if (!m.cls) {
            m.cls = cls;
            m.duration = R::FindPropertyOffset(cls, L"Duration");
            int32_t off = -1;
            uint8_t mask = 0;
            if (R::FindBoolProperty(cls, L"bLooping", off, mask)) {
                m.looping = off;
                m.loopingMask = mask;
            }
        }
        found = &m;
        break;
    }
    if (!found) return;
    duration = Member<float>(sound, found->duration, -1.f);
    looping = (found->looping >= 0 && (static_cast<uint8_t*>(sound)[found->looping] & found->loopingMask) != 0) ||
              duration >= kEndless;
}

bool ActiveMontage(void* mesh, PlayingMontage& out) {
    void* const animation = anim::AnimInstanceOf(mesh);
    if (!animation || !g_current.Get()) return false;
    ParamFrame current(g_current.fn);
    if (!current.valid() || !Call(animation, current)) return false;
    out.montage = current.Get<void*>(L"ReturnValue");
    return out.montage && AskMontage(animation, g_position, out.montage, out.position) &&
           AskMontage(animation, g_rate, out.montage, out.rate) &&
           AskMontage(animation, g_section, out.montage, out.section);
}

int MontageSections(void* montage) {
    const uint8_t* data = nullptr;
    int32_t num = 0;
    return SectionsOf(montage, data, num) ? num : -1;
}

R::FName MontageSectionName(void* montage, int section) {
    R::FName name{};
    SectionMember(montage, section, &SectionLayout::name, name);
    return name;
}

int MontageSectionIndex(void* montage, R::FName name) {
    if (name.ComparisonIndex == 0 && name.Number == 0) return -1;
    const int sections = MontageSections(montage);
    for (int i = 0; i < sections; ++i) {
        const R::FName at = MontageSectionName(montage, i);
        if (at.ComparisonIndex == name.ComparisonIndex && at.Number == name.Number) return i;
    }
    return -1;
}

bool MontageSectionLoops(void* montage, int section) {
    R::FName next{};
    return SectionMember(montage, section, &SectionLayout::next, next) && MontageSectionIndex(montage, next) == section;
}

bool MontageSectionSpan(void* montage, int section, float& start, float& end) {
    static R::InstanceOffset s_length{L"SequenceLength"};
    const float length = Member<float>(montage, montage ? s_length.Of(montage) : -1, -1.f);
    if (!(length > 0.f) || !SectionMember(montage, section, &SectionLayout::start, start)) return false;
    end = length;
    float other = 0.f;
    // The array need not be in time order.
    for (int i = 0; SectionMember(montage, i, &SectionLayout::start, other); ++i)
        if (other > start && other < end) end = other;
    return true;
}

bool WalkMontage(void* montage, int section, float position, float seconds, MontageWalk& out) {
    float start = 0.f, end = 0.f;
    if (section >= 0) {
        if (!MontageSectionSpan(montage, section, position, end)) return false;
    } else {  // the section `position` lies in: of those that start at or before it, the latest
        float latest = -1.f;
        for (int i = 0; MontageSectionSpan(montage, i, start, end); ++i) {
            if (start <= position && start > latest) {
                latest = start;
                section = i;
            }
        }
    }
    for (int passed = 0; passed < kMaxWalk; ++passed) {
        R::FName next{};
        if (!MontageSectionSpan(montage, section, start, end) ||
            !SectionMember(montage, section, &SectionLayout::next, next))
            return false;
        const float left = end > position ? end - position : 0.f;
        if (seconds < left) {
            out = {false, position + seconds};
            return true;
        }
        seconds -= left;
        section = MontageSectionIndex(montage, next);
        if (section < 0) {
            out = {true, end};
            return true;
        }
        if (!MontageSectionSpan(montage, section, position, end)) return false;
    }
    return false;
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

void* SpawnEffectAt(void* worldContext, void* effect, const FVector& place, const FRotator& turn, const FVector& scale) {
    if (!worldContext || !effect || !g_emitter.Ready()) return nullptr;
    ParamFrame f(g_emitter.fn);
    if (!f.valid()) return nullptr;
    f.Set<void*>(L"WorldContextObject", worldContext);
    f.Set<void*>(L"EmitterTemplate", effect);
    f.SetRaw(L"Location", &place, sizeof(place));
    f.SetRaw(L"Rotation", &turn, sizeof(turn));
    f.SetRaw(L"Scale", &scale, sizeof(scale));
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);
    f.Set<bool>(L"bAutoActivateSystem", true);
    return Call(g_emitter.self, f) ? f.Get<void*>(L"ReturnValue") : nullptr;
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
