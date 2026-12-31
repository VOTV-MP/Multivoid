// ue_wrap/engine/engine_audio_stream.h -- a PCM stream played through the engine's own audio: a streaming sound wave
// (the RuntimeAudioImporter plugin the game ships), an audio component attached to an actor or playing in 2D, and the audio
// mixer's spectral analysis of the master submix. Engine-wrapper layer (principle 7): each call marshals one reflected UFunction
// call or field write, with no gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/engine/engine_audio_stream.cpp.
//
// The wave is a NewObject the engine's collector cannot see from C++: the caller holds it in a ue_wrap::GcPin beside whatever owns
// it. The attached component is owned by the actor it is attached to; a 2D one by the world.

#pragma once

#include <cstdint>
#include <string>

namespace ue_wrap::engine {

// ERuntimeRAWAudioFormat's values for the format a stream is fed in.
enum class RawPcmFormat : uint8_t { Int16 = 2, Float32 = 6 };

// EAudioComponentPlayState.
enum class AudioPlayState : int32_t { Playing = 0, Stopped = 1, Paused = 2, FadingIn = 3, FadingOut = 4, Unreadable = -1 };

// UStreamingSoundWave::CreateStreamingSoundWave (a static, dispatched on the class's default object): a new, empty streaming wave,
// or null. The caller pins it.
void* CreateStreamingSoundWave();

// UImportedSoundWave::SetInitialDesiredSampleRate and SetInitialDesiredNumOfChannels. True when both calls ran and both answered true.
bool SetStreamingWaveShape(void* wave, int32_t sampleRate, int32_t channels);

// USoundWave's own sound class (USoundBase::SoundClassObject), taken when the wave starts to play. False when the member does not resolve.
bool SetSoundWaveClass(void* wave, void* soundClass);

// UStreamingSoundWave::SetStopSoundOnPlaybackFinish (RuntimeAudioImporter.hpp:226): with it on, the engine stops the sound by itself
// once the wave has played everything appended to it; off, a dry streaming wave waits for more. False when the call did not dispatch.
bool SetStreamingWaveStopOnPlaybackFinish(void* wave, bool stop);

// UStreamingSoundWave::AppendAudioDataFromRAW: `bytes` of interleaved PCM in `format`, queued behind what the wave already holds.
// `pcm` stays the caller's: the call copies it. False when the call did not dispatch.
bool AppendStreamingWavePcm(void* wave, const void* pcm, int32_t bytes, RawPcmFormat format, int32_t sampleRate, int32_t channels);

// How far a spawn got: Spawned when it returned a component.
enum class SpawnSoundStage : int32_t { Spawned, NullArgument, Unresolved, FrameInvalid, NotDispatched, ReturnedNull };

// UGameplayStatics::SpawnSoundAttached with the attachment at the component's origin (KeepRelativeOffset) on `socket` (a socket or
// bone name; null or a name the mesh lacks leaves it at the component's own origin), `falloff` its attenuation asset (null: the
// sound's own) and no concurrency settings. The engine starts the sound itself. The audio component, or null; `stage`, when
// given, says how far the call got.
void* SpawnSoundAttached(void* sound, void* attachTo, const wchar_t* socket, float volume, float pitch, bool stopWithOwner, bool autoDestroy,
                         SpawnSoundStage* stage = nullptr, void* falloff = nullptr);

// UGameplayStatics::SpawnSound2D: the sound with no position, no attenuation and no spatialization, not attached to anything.
// `worldContext` is any live world object. The audio component, or null.
void* SpawnSound2D(void* worldContext, void* sound, float volume, float pitch, bool autoDestroy, SpawnSoundStage* stage = nullptr);

// The attenuation a component carries of its own: UAudioComponent::bOverrideAttenuation (Engine.hpp:9219) and AttenuationOverrides, an
// FSoundAttenuationSettings (:9240; its FBaseAttenuationSettings parent :817 holds DistanceAlgorithm, AttenuationShape,
// AttenuationShapeExtents and FalloffDistance, its own :5565 bAttenuate, bSpatialize and bEnableReverbSend), every field found by reflection and written in place.
struct AttenuationOverride {
    uint8_t distanceAlgorithm = 0;   // EAttenuationDistanceModel::Linear (Engine_enums.hpp:263)
    uint8_t shape = 0;               // EAttenuationShape::Sphere
    float   innerRadiusCm = 0.f;     // AttenuationShapeExtents.X: the sphere's inner radius, where the falloff begins
    float   falloffCm = 0.f;         // FalloffDistance: the distance from the inner radius to silence
    bool    attenuate = true;        // bAttenuate: the engine's own distance term
    bool    spatialize = true;       // bSpatialize: the engine's panning
    bool    reverbSend = true;       // bEnableReverbSend: the engine feeds the sound to the place's reverb, 30% of it near and 95% far
    float   omniRadiusCm = 0.f;      // OmniRadius (:5565's struct): nearer than this the panning fades out to all sides
};
// False when the struct or one of its fields does not resolve; `report` (when given) names each field written with its offset. The
// component takes the override at its next Play, which a freshly spawned component has not yet reached.
bool SetAudioComponentAttenuationOverride(void* component, const AttenuationOverride& cfg, std::string* report);

// The game's own volume call for one of its sound classes, by the class's name (ULowEntryExtendedStandardLibrary::SoundClass_SetVolume, which
// its volume sliders use), and its reader. False when the class, the function or a parameter does not resolve.
bool SetSoundClassVolume(const wchar_t* soundClass, float volume);
bool GetSoundClassVolume(const wchar_t* soundClass, float& volume);

// UGameplayStatics::ActivateReverbEffect of the game's reverb asset `effect` under `tag` at a priority over the game's own, and
// DeactivateReverbEffect of that tag. False when the asset or the function does not resolve.
bool ActivateReverb(void* worldContext, const wchar_t* effect, const wchar_t* tag, float priority);
bool DeactivateReverb(void* worldContext, const wchar_t* tag);

// UAudioComponent::Play(StartTime) and ::Stop. A Play on a component that is Playing stops it: call it only on one that is not.
// False when the call did not dispatch.
bool AudioComponentPlay(void* component, float startTime);
bool AudioComponentStop(void* component);

// UAudioComponent::GetPlayState; Unreadable when the call did not dispatch.
AudioPlayState AudioComponentPlayState(void* component);

// UAudioMixerBlueprintLibrary::StartAnalyzingOutput on the master submix (a null submix): the engine's spectral analysis of the mix, FFT
// size Small, linear peak interpolation, a Hann window, a hop of a quarter of the window, magnitude spectrum. False when the call did not
// dispatch.
bool StartMasterAnalysis(void* worldContext);
bool StopMasterAnalysis(void* worldContext);

// UAudioMixerBlueprintLibrary::GetMagnitudeForFrequencies on the master submix: the analysis' latest magnitude at `hz`. False when the
// call did not dispatch or the analysis answered nothing.
bool ReadMasterMagnitude(void* worldContext, float hz, float& magnitude);

}  // namespace ue_wrap::engine
