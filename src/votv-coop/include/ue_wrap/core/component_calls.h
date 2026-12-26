// ue_wrap/core/component_calls.h -- GENERIC reflected component/widget calls.
//
// The helpers are not desk-specific: each resolves its UFunction lazily from the PASSED
// object's own class and caches it, so any module driving a UTextBlock / UAudioComponent /
// UActorComponent / USceneComponent through reflection can use them.
// Game thread (reflected UFunction dispatch).

#pragma once

namespace ue_wrap::component_calls {

// UTextBlock::SetText(FText) -- param name InText/inText resolved once.
bool SetText(void* textBlock, const wchar_t* text);

// UAudioComponent::SetSound(USoundBase*).
bool SetSound(void* comp, void* sound);

// UActorComponent::Activate(bReset): a cue restarts from the top by default; a caller whose original call left bReset false passes false.
bool Activate(void* comp, bool reset = true);

// UActorComponent::SetActive(bNewActive, bReset), resolved on the component's class through the dispatch cache,
// which climbs to UActorComponent, where the function is declared.
bool SetActive(void* comp, bool value, bool reset);

// Whether the component is active: UActorComponent::bIsActive, the bit its IsActive returns, read where it lives (the field is
// declared on UActorComponent, so one offset answers for every component class; no dispatch, no frame, any tick). The result is
// true when it read; `active` is false when it did not (a null component, or the field did not resolve).
bool IsActive(void* comp, bool& active);

// UAudioComponent::SetVolumeMultiplier(float). The caller owns any clamping
// semantics (e.g. the desk's FClamp(v/10, 0.1, 5)).
bool SetVolumeMultiplier(void* comp, float mult);

// UAudioComponent::SetPitchMultiplier(float), resolved on the component's class through the dispatch cache.
bool SetPitchMultiplier(void* comp, float mult);
// UAudioComponent::PitchMultiplier, read where it lives (no dispatch). False on a null or dead component or a class
// without the property.
bool ReadPitchMultiplier(void* comp, float& out);

// USceneComponent::SetWorldScale3D(FVector) with the same scale on all three axes.
bool SetWorldScale3D(void* comp, float uniformScale);

// UFXSystemComponent::SetFloatParameter(ParameterName, Param), declared on the parent of every particle component.
bool SetFloatParameter(void* comp, const wchar_t* name, float value);

// The value the component holds for the float parameter `name`, read from its InstanceParameters (there is no reflected
// getter). False when nothing has set it, or the field does not resolve.
bool ReadFloatParameter(void* comp, const wchar_t* name, float& out);

// Dispatch a parameterless UFunction on obj (fn already resolved by the caller).
bool CallParamless(void* obj, void* fn);

// Dispatch the parameterless UFunction `verb` on obj, looked up on obj's own class through the
// dispatch cache, which climbs to the declaring class. False when it does not resolve or the call
// fails.
bool CallParamlessNamed(void* obj, const wchar_t* verb);

}  // namespace ue_wrap::component_calls
