// ue_wrap/engine/creature_presenter.h -- the engine's plays by which an actor shows what it does, and the reads that
// name them: an effect at a place, a montage through the Blueprint's own proxy, an audio component's and a particle
// component's own verbs, the sections of a montage, and what class of component one is. A sound at a place is
// ue_wrap/engine/engine_audio. Engine-wrapper layer (principle 7): no network and no coop state. Game thread.

#pragma once

#include "ue_wrap/core/reflection.h"  // FName
#include "ue_wrap/core/types.h"

namespace ue_wrap::creature_presenter {

// Is `component`, a live object, of the engine's class of that kind or of one below it?
bool IsAudioComponent(void* component);
bool IsParticleComponent(void* component);
bool IsMeshComponent(void* component);  // a skeletal mesh component
bool IsSceneComponent(void* component);

// What a component holds: an audio component's sound and multipliers, a particle component's template. Null, or -1
// for a multiplier, where the component's class has no such member. A class's offsets are looked up once.
void* AudioSound(void* component);
float AudioVolume(void* component);
float AudioPitch(void* component);
void* ParticleTemplate(void* component);

// A sound asset's length (USoundBase::Duration, -1 when it does not read) and whether it loops: its own bLooping, or
// the engine's endless length, which a looping cue reports. A class's offsets are looked up once.
void ReadSound(void* sound, float& duration, bool& looping);

// The montage the mesh's anim instance plays now, and where it stands in it; false when it plays none.
struct PlayingMontage {
    void* montage;
    float rate;
    float position;
    reflection::FName section;
};
bool ActiveMontage(void* mesh, PlayingMontage& out);

// The number of sections of a montage (UAnimMontage::CompositeSections), -1 when it does not read.
int MontageSections(void* montage);
// The name of section `section`; None outside the montage's sections.
reflection::FName MontageSectionName(void* montage, int section);
// The place of the section named `name` among the montage's sections; -1 when none has it (None too).
int MontageSectionIndex(void* montage, reflection::FName name);
// Is section `section` followed by itself (FCompositeSection::NextSectionName)? False outside the montage's sections.
bool MontageSectionLoops(void* montage, int section);
// Where section `section` starts and ends in the montage's own seconds: it starts at its FCompositeSection's
// LinkValue and ends where the next one in time starts, the last at the montage's length. False outside the sections,
// or when they do not read.
bool MontageSectionSpan(void* montage, int section, float& start, float& end);

// Where a montage stands `seconds` of its own time after it stood at the start of section `section`, or, with `section`
// under 0, at `position`. A section that ends goes on in the one its NextSectionName names; when it names none the
// montage ends with it. False when the sections do not read, or after more sections than a walk passes.
struct MontageWalk {
    bool ended;
    float position;  // meaningless when ended
};
bool WalkMontage(void* montage, int section, float position, float seconds, MontageWalk& out);

// UPlayMontageCallbackProxy::CreateProxyObjectForPlayMontage, the Blueprint node's own call: `montage` on `mesh` at
// `rate`, from `position` seconds, from `section` (None for the start). False when the call did not run.
bool PlayMontage(void* mesh, void* montage, float rate, float position, reflection::FName section);

// UGameplayStatics::SpawnEmitterAtLocation, the emitter destroying itself when done. Its component, or null when it
// spawned none.
void* SpawnEffectAt(void* worldContext, void* effect, const FVector& place, const FRotator& turn, const FVector& scale);

// The audio component plays: `sound` set first when it holds another (null leaves its own), then the volume and pitch
// multipliers. `restart` starts it from the top (Play); without it a component that already plays goes on
// (Activate without reset). False when a call did not run.
bool PlayAudio(void* component, void* sound, float volume, float pitch, bool restart);
bool StopAudio(void* component);

// The particle component at `relative` to its parent, activated; `restart` resets it first. False when a call did not
// run.
bool Burst(void* component, const FVector& relative, bool restart);

}  // namespace ue_wrap::creature_presenter
