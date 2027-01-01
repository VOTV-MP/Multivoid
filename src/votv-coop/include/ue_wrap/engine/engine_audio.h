// ue_wrap/engine/engine_audio.h -- playing a sound at a world location, with the attenuation the
// game uses. Engine-wrapper layer (principle 7): each call marshals one UFunction call or one
// reflected field access, with no gameplay, network or coop state. Game thread unless a
// declaration says otherwise. Implementation: src/ue_wrap/engine/engine_audio.cpp.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace ue_wrap::engine {

// USoundAttenuation config; the enum values follow UE4.27's EAttenuationShape / DistanceModel /
// FalloffMode, and the defaults are the flashlight-click tuning.
struct SoundAttenuationConfig {
    uint8_t shape              = 0;        // 0=Sphere, 1=Box, 2=Capsule, 3=Cone
    uint8_t distanceAlgorithm  = 2;        // 0=Linear, 1=Logarithmic, 2=Inverse, ...
    uint8_t falloffMode        = 0;        // 0=Continues, 1=Hold
    float   extents[3]         = {2000.f, 0.f, 0.f};  // sphere: extents[0] = radius (cm)
    float   falloffDistance    = 20000.f;             // cm beyond extents until silence
    float   coneOffset         = 0.f;
    float   dBAttenuationAtMax = -60.f;
    bool    attenuate          = true;     // FlagsByte bit 0
    bool    spatialize         = true;     // FlagsByte bit 1
};

// Construct a USoundAttenuation (SpawnObject plus raw field writes; the fields have no setters) and
// AddToRoot it: callers keep the pointer in a C++ static, invisible to UE's GC, and an unrooted
// object would be reaped under PlaySoundAtLocation. nullptr on failure. Game thread.
void* SpawnSoundAttenuation(const SoundAttenuationConfig& cfg);

// UGameplayStatics::PlaySoundAtLocation: a one-shot 3D sound at `location` owned by `worldContext`;
// `attenuation` may be null (2D). Game thread.
void PlaySoundAtLocation(void* worldContext, void* sound, const FVector& location,
                         void* attenuation, float volume = 1.f, float pitch = 1.f);

// UGameplayStatics::PlaySound2D: a one-shot sound with no place, heard by this machine's player at one level
// anywhere. `uiSound` is the native bIsUISound. Game thread.
void PlaySound2D(void* worldContext, void* sound, float volume, float pitch, float startTime, bool uiSound);

// What the audio component a Blueprint class gives each instance holds: its sound, falloff (may be null), volume and
// pitch.
struct ClassAudio {
    void* sound = nullptr;
    void* falloff = nullptr;
    float volume = 1.f;
    float pitch = 1.f;
};

// `templateName` is the class's component template ("Audio_GEN_VARIABLE"). False while the class is not loaded, or
// when the template or one of its fields is not found, or it holds no sound. Game thread.
bool ReadClassAudio(const wchar_t* className, const wchar_t* templateName, ClassAudio& out);

// A sound asset's name across machines, its class, package and own name as the engine's GetFullName writes an
// asset's ("SoundWave /Game/audio/effects/x.x"). Empty when `sound` is not an asset's (its outer is no package).
std::wstring SoundName(void* sound);

// The loaded sound asset SoundName names, or null. Walks that class's instances in the object index, never
// the object array, and remembers each answer while it lives. Game thread.
void* FindSound(const std::wstring& name);

}  // namespace ue_wrap::engine
