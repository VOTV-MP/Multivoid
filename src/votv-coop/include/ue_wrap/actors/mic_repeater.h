// ue_wrap/actors/mic_repeater.h -- the repeater toy (prop_micRepeater_C): its `isStreaming`, which its record carries at
// bools[1][0] and its label shows, whether its capture component `audioStream` runs, and the game's own recording
// and use of it. Engine-wrapper layer (principle 7). Game thread.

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

// The toy's own game use: `runs` when its stream stands, its playback (`Audio`) or its capture (`audioStream`, or
// the recording's own capture) runs; `recorded` when a recording of the game lies there. False when a field does not
// resolve, and both are then false.
bool ReadGameUse(void* toy, bool& runs, bool& recorded);

// Whether a recording of the game lies there, from the field alone, with no engine call: the label asks it at every look.
// False when the field does not resolve.
bool ReadRecorded(void* toy);

// Lets the game's recording go (`recorded` empty), as the toy's own record and clear do.
bool ClearRecorded(void* toy);

// Lays `wave` in `recorded`. The one caller is a drill, which lays an empty wave there to ask the rules over a recording of
// the game, presses nothing while it lies and clears it in the same tick. False when the field does not resolve.
bool WriteRecorded(void* toy, void* wave);

// The toy's `startStreaming`, called by reflection. Its body activates the stream's capture: the one caller is a drill
// whose guard stops that body. False when the function does not resolve or the call fails.
bool CallStartStreaming(void* toy);

// The toy's `setFace`: its face and glow for a voice of that volume, 0..1; 0 rests it.
bool CallSetFace(void* toy, float volume);

}  // namespace ue_wrap::mic_repeater
