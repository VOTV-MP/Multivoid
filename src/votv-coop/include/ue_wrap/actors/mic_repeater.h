// ue_wrap/actors/mic_repeater.h -- the repeater toy (prop_micRepeater_C): its `isStreaming`, which its record carries at
// bools[1][0] and its label shows, and whether its capture component `audioStream` runs. Engine-wrapper layer
// (principle 7). Game thread.

#pragma once

namespace ue_wrap::mic_repeater {

// The class's leaf name, as the object index and a spawn know it.
inline constexpr const wchar_t* kClassName = L"prop_micRepeater_C";

// Whether `obj` is a repeater toy.
bool Is(void* obj);

// The toy's `isStreaming`. False when the field does not resolve on the object's class.
bool ReadStreaming(void* toy, bool& streaming);
bool WriteStreaming(void* toy, bool streaming);

// Whether the toy's capture component is active; a toy that holds no component has an inactive one. False when the
// component field or the component's active bit does not resolve, and `active` is then false.
bool ReadCaptureActive(void* toy, bool& active);

// The toy's `startStreaming`, called by reflection. Its body activates the stream's capture: the one caller is a drill
// whose guard stops that body. False when the function does not resolve or the call fails.
bool CallStartStreaming(void* toy);

}  // namespace ue_wrap::mic_repeater
