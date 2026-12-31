// ue_wrap/engine/engine_audio_stream.cpp -- see ue_wrap/engine/engine_audio_stream.h.
//
// A static UFunction is dispatched on its class's default object, resolved from that class's own function list
// (engine_audio.cpp's PlaySoundAtLocation is the same shape); an instance function resolves on the object's own class
// through the dispatch cache, which climbs to the declaring class (UImportedSoundWave and UActorComponent members are
// reached from the streaming wave and the audio component). A TArray parameter points at the CALLER's buffer for the
// call's duration: the thunk copies it.

#include "ue_wrap/engine/engine_audio_stream.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"

#include <cstdio>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

struct TArrayRaw {
    uint8_t* Data;
    int32_t  Num;
    int32_t  Max;
};

// The class default object of `className` and its own static `fnName`, resolved on first use and kept.
struct StaticCall {
    void* cdo = nullptr;
    void* fn = nullptr;
    bool Resolve(const wchar_t* className, const wchar_t* fnName) {
        if (!cdo) cdo = R::FindClassDefaultObject(className);
        if (cdo && !fn) {
            if (void* cls = R::ClassOf(cdo)) fn = R::FindFunction(cls, fnName);
        }
        return cdo && fn;
    }
};

// The UFunction `name` an instance of `object`'s class dispatches, or null.
void* InstanceFn(void* object, const wchar_t* name) {
    return object ? R::FindDispatchFunctionCached(R::ClassOf(object), name) : nullptr;
}

bool CallIntSetter(void* object, const wchar_t* name, const wchar_t* param, int32_t value) {
    void* fn = InstanceFn(object, name);
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<int32_t>(param, value);
    return Call(object, f) && f.Get<bool>(L"ReturnValue");
}

}  // namespace

void* CreateStreamingSoundWave() {
    static StaticCall s;
    if (!s.Resolve(L"StreamingSoundWave", L"CreateStreamingSoundWave")) return nullptr;
    ParamFrame f(s.fn);
    if (!f.valid() || !Call(s.cdo, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

bool SetStreamingWaveShape(void* wave, int32_t sampleRate, int32_t channels) {
    const bool rate = CallIntSetter(wave, L"SetInitialDesiredSampleRate", L"DesiredSampleRate", sampleRate);
    const bool chans = CallIntSetter(wave, L"SetInitialDesiredNumOfChannels", L"DesiredNumOfChannels", channels);
    return rate && chans;
}

bool SetSoundWaveClass(void* wave, void* soundClass) {
    static int32_t s_off = -1;
    if (s_off < 0 && wave) s_off = R::FindPropertyOffset(R::ClassOf(wave), L"SoundClassObject");
    if (!wave || s_off < 0) return false;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(wave) + s_off) = soundClass;
    return true;
}

bool SetStreamingWaveStopOnPlaybackFinish(void* wave, bool stop) {
    void* fn = InstanceFn(wave, L"SetStopSoundOnPlaybackFinish");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<bool>(L"bStop", stop);
    return Call(wave, f);
}

bool AppendStreamingWavePcm(void* wave, const void* pcm, int32_t bytes, RawPcmFormat format, int32_t sampleRate, int32_t channels) {
    void* fn = InstanceFn(wave, L"AppendAudioDataFromRAW");
    if (!fn || !pcm || bytes <= 0) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    const TArrayRaw data{static_cast<uint8_t*>(const_cast<void*>(pcm)), bytes, bytes};
    f.SetRaw(L"RAWData", &data, sizeof(data));
    f.Set<uint8_t>(L"RAWFormat", static_cast<uint8_t>(format));
    f.Set<int32_t>(L"InSampleRate", sampleRate);
    f.Set<int32_t>(L"NumOfChannels", channels);
    return Call(wave, f);
}

void* SpawnSoundAttached(void* sound, void* attachTo, const wchar_t* socket, float volume, float pitch, bool stopWithOwner, bool autoDestroy,
                         SpawnSoundStage* stage, void* falloff) {
    static StaticCall s;
    SpawnSoundStage local = SpawnSoundStage::Spawned;
    SpawnSoundStage& why = stage ? *stage : local;
    why = SpawnSoundStage::NullArgument;
    if (!sound || !attachTo) return nullptr;
    why = SpawnSoundStage::Unresolved;
    if (!s.Resolve(P::name::GameplayStaticsClass, L"SpawnSoundAttached")) return nullptr;
    why = SpawnSoundStage::FrameInvalid;
    ParamFrame f(s.fn);
    if (!f.valid()) return nullptr;
    const FVector loc{};
    const FRotator rot{};
    f.Set<void*>(L"Sound", sound);
    f.Set<void*>(L"AttachToComponent", attachTo);
    if (socket && socket[0]) {
        const R::FName name = fname_utils::StringToFName(socket);
        f.SetRaw(L"AttachPointName", &name, sizeof(name));
    }
    f.SetRaw(L"Location", &loc, sizeof(loc));
    f.SetRaw(L"Rotation", &rot, sizeof(rot));
    f.Set<uint8_t>(L"LocationType", 0);  // EAttachLocation::KeepRelativeOffset
    f.Set<bool>(L"bStopWhenAttachedToDestroyed", stopWithOwner);
    f.Set<float>(L"VolumeMultiplier", volume);
    f.Set<float>(L"PitchMultiplier", pitch);
    f.Set<float>(L"StartTime", 0.f);
    f.Set<void*>(L"AttenuationSettings", falloff);
    f.Set<void*>(L"ConcurrencySettings", nullptr);
    f.Set<bool>(L"bAutoDestroy", autoDestroy);
    why = SpawnSoundStage::NotDispatched;
    if (!Call(s.cdo, f)) return nullptr;
    void* const comp = f.Get<void*>(L"ReturnValue");
    why = comp ? SpawnSoundStage::Spawned : SpawnSoundStage::ReturnedNull;
    return comp;
}

void* SpawnSound2D(void* worldContext, void* sound, float volume, float pitch, bool autoDestroy, SpawnSoundStage* stage) {
    static StaticCall s;
    SpawnSoundStage local = SpawnSoundStage::Spawned;
    SpawnSoundStage& why = stage ? *stage : local;
    why = SpawnSoundStage::NullArgument;
    if (!sound || !worldContext) return nullptr;
    why = SpawnSoundStage::Unresolved;
    if (!s.Resolve(P::name::GameplayStaticsClass, L"SpawnSound2D")) return nullptr;
    why = SpawnSoundStage::FrameInvalid;
    ParamFrame f(s.fn);
    if (!f.valid()) return nullptr;
    f.Set<void*>(L"WorldContextObject", worldContext);
    f.Set<void*>(L"Sound", sound);
    f.Set<float>(L"VolumeMultiplier", volume);
    f.Set<float>(L"PitchMultiplier", pitch);
    f.Set<float>(L"StartTime", 0.f);
    f.Set<void*>(L"ConcurrencySettings", nullptr);
    f.Set<bool>(L"bPersistAcrossLevelTransition", false);
    f.Set<bool>(L"bAutoDestroy", autoDestroy);
    why = SpawnSoundStage::NotDispatched;
    if (!Call(s.cdo, f)) return nullptr;
    void* const comp = f.Get<void*>(L"ReturnValue");
    why = comp ? SpawnSoundStage::Spawned : SpawnSoundStage::ReturnedNull;
    return comp;
}

bool SetAudioComponentAttenuationOverride(void* component, const AttenuationOverride& cfg, std::string* report) {
    void* const cls = component ? R::ClassOf(component) : nullptr;
    const int32_t off = cls ? R::FindPropertyOffset(cls, L"AttenuationOverrides") : -1;
    void* const settings = cls ? R::PropertyInnerStruct(cls, L"AttenuationOverrides") : nullptr;
    if (off < 0 || !settings) return false;
    auto* const base = static_cast<uint8_t*>(component) + off;
    std::string said;
    auto note = [&](const char* name, int32_t at) {
        char b[48];
        std::snprintf(b, sizeof(b), "%s%s@+0x%X", said.empty() ? "" : " ", name, static_cast<unsigned>(at));
        said += b;
    };
    // A member of the struct or one of its parents: the struct's own fields are listed without the climb.
    auto member = [&](const wchar_t* name, int32_t& at) {
        for (void* s = settings; s; s = R::SuperStructOf(s))
            for (const R::StructFieldInfo& f : R::EnumerateStructFields(s))
                if (f.name == name) {
                    at = f.offset;
                    return true;
                }
        return false;
    };
    auto flag = [&](const wchar_t* name, bool on, const char* label) {
        for (void* s = settings; s; s = R::SuperStructOf(s)) {
            int32_t at = -1;
            uint8_t mask = 0;
            if (!R::FindBoolProperty(s, name, at, mask)) continue;
            if (on) base[at] |= mask; else base[at] = static_cast<uint8_t>(base[at] & ~mask);
            note(label, at);
            return true;
        }
        return false;
    };
    int32_t at = 0;
    bool ok = true;
    if (member(L"DistanceAlgorithm", at)) { base[at] = cfg.distanceAlgorithm; note("DistanceAlgorithm", at); } else ok = false;
    if (member(L"AttenuationShape", at)) { base[at] = cfg.shape; note("AttenuationShape", at); } else ok = false;
    if (member(L"AttenuationShapeExtents", at)) {
        float* const e = reinterpret_cast<float*>(base + at);
        e[0] = cfg.innerRadiusCm;
        e[1] = 0.f;
        e[2] = 0.f;
        note("AttenuationShapeExtents", at);
    } else ok = false;
    if (member(L"FalloffDistance", at)) { *reinterpret_cast<float*>(base + at) = cfg.falloffCm; note("FalloffDistance", at); } else ok = false;
    if (member(L"OmniRadius", at)) { *reinterpret_cast<float*>(base + at) = cfg.omniRadiusCm; note("OmniRadius", at); } else ok = false;
    ok = flag(L"bAttenuate", cfg.attenuate, "bAttenuate") && ok;
    ok = flag(L"bSpatialize", cfg.spatialize, "bSpatialize") && ok;
    ok = flag(L"bEnableReverbSend", cfg.reverbSend, "bEnableReverbSend") && ok;
    int32_t overrideAt = -1;
    uint8_t overrideMask = 0;
    if (R::FindBoolProperty(cls, L"bOverrideAttenuation", overrideAt, overrideMask)) {
        static_cast<uint8_t*>(component)[overrideAt] |= overrideMask;
        note("bOverrideAttenuation(component)", overrideAt);
    } else {
        ok = false;
    }
    if (report) *report = said;
    return ok;
}

bool AudioComponentPlay(void* component, float startTime) {
    void* fn = InstanceFn(component, L"Play");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<float>(L"StartTime", startTime);
    return Call(component, f);
}

bool AudioComponentStop(void* component) {
    void* fn = InstanceFn(component, L"Stop");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && Call(component, f);
}

AudioPlayState AudioComponentPlayState(void* component) {
    void* fn = InstanceFn(component, L"GetPlayState");
    if (!fn) return AudioPlayState::Unreadable;
    ParamFrame f(fn);
    if (!f.valid() || !Call(component, f)) return AudioPlayState::Unreadable;
    return static_cast<AudioPlayState>(f.Get<uint8_t>(L"ReturnValue"));
}

bool SetSoundClassVolume(const wchar_t* soundClass, float volume) {
    static StaticCall s;
    void* const c = R::FindObject(soundClass, L"SoundClass");
    if (!c || !s.Resolve(L"LowEntryExtendedStandardLibrary", L"SoundClass_SetVolume")) return false;
    ParamFrame f(s.fn);
    return f.valid() && f.Set<void*>(L"SoundClass", c) && f.Set<float>(L"Volume", volume) && Call(s.cdo, f);
}

bool GetSoundClassVolume(const wchar_t* soundClass, float& volume) {
    static StaticCall s;
    void* const c = R::FindObject(soundClass, L"SoundClass");
    if (!c || !s.Resolve(L"LowEntryExtendedStandardLibrary", L"SoundClass_GetVolume")) return false;
    ParamFrame f(s.fn);
    if (!f.valid() || !f.Set<void*>(L"SoundClass", c) || !Call(s.cdo, f)) return false;
    volume = f.Get<float>(L"ReturnValue");
    return true;
}

bool ActivateReverb(void* worldContext, const wchar_t* effect, const wchar_t* tag, float priority) {
    static StaticCall s;
    void* const asset = R::FindObject(effect, L"ReverbEffect");
    if (!worldContext || !asset || !s.Resolve(L"GameplayStatics", L"ActivateReverbEffect")) return false;
    ParamFrame f(s.fn);
    const R::FName name = fname_utils::StringToFName(tag);
    return f.valid() && f.Set<void*>(L"WorldContextObject", worldContext) && f.Set<void*>(L"ReverbEffect", asset) &&
           f.SetRaw(L"TagName", &name, sizeof(name)) && f.Set<float>(L"Priority", priority) && f.Set<float>(L"Volume", 1.f) &&
           f.Set<float>(L"FadeTime", 0.1f) && Call(s.cdo, f);
}

bool DeactivateReverb(void* worldContext, const wchar_t* tag) {
    static StaticCall s;
    if (!worldContext || !s.Resolve(L"GameplayStatics", L"DeactivateReverbEffect")) return false;
    ParamFrame f(s.fn);
    const R::FName name = fname_utils::StringToFName(tag);
    return f.valid() && f.Set<void*>(L"WorldContextObject", worldContext) && f.SetRaw(L"TagName", &name, sizeof(name)) && Call(s.cdo, f);
}

bool StartMasterAnalysis(void* worldContext) {
    static StaticCall s;
    if (!worldContext || !s.Resolve(L"AudioMixerBlueprintLibrary", L"StartAnalyzingOutput")) return false;
    ParamFrame f(s.fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", worldContext);
    f.Set<void*>(L"SubmixToAnalyze", nullptr);
    f.Set<uint8_t>(L"FFTSize", 2);                // EFFTSize::Small
    f.Set<uint8_t>(L"InterpolationMethod", 1);    // EFFTPeakInterpolationMethod::Linear
    f.Set<uint8_t>(L"WindowType", 2);             // EFFTWindowType::Hann
    f.Set<float>(L"HopSize", 0.25f);
    f.Set<uint8_t>(L"SpectrumType", 0);           // EAudioSpectrumType::MagnitudeSpectrum
    return Call(s.cdo, f);
}

bool StopMasterAnalysis(void* worldContext) {
    static StaticCall s;
    if (!worldContext || !s.Resolve(L"AudioMixerBlueprintLibrary", L"StopAnalyzingOutput")) return false;
    ParamFrame f(s.fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", worldContext);
    f.Set<void*>(L"SubmixToStopAnalyzing", nullptr);
    return Call(s.cdo, f);
}

bool ReadMasterMagnitude(void* worldContext, float hz, float& magnitude) {
    static StaticCall s;
    if (!worldContext || !s.Resolve(L"AudioMixerBlueprintLibrary", L"GetMagnitudeForFrequencies")) return false;
    ParamFrame f(s.fn);
    if (!f.valid()) return false;
    const TArrayRaw frequencies{reinterpret_cast<uint8_t*>(&hz), 1, 1};
    f.Set<void*>(L"WorldContextObject", worldContext);
    f.SetRaw(L"Frequencies", &frequencies, sizeof(frequencies));
    f.Set<void*>(L"SubmixToAnalyze", nullptr);
    if (!Call(s.cdo, f)) return false;
    // The out array is the engine's allocation, written into our frame: read it, then give it back to the engine's heap.
    TArrayRaw out{};
    f.GetRaw(L"Magnitudes", &out, sizeof(out));
    const bool have = out.Data && out.Num > 0;
    if (have) magnitude = *reinterpret_cast<const float*>(out.Data);
    if (out.Data) R::EngineFree(out.Data);
    return have;
}

}  // namespace ue_wrap::engine
