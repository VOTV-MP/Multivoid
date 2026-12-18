// ue_wrap/desk/desk_audio.h -- engine access for the desk's unit-1 AUDIO components and the refiner's deny.
// Principle-7 engine-wrapper layer: no network logic; coop::desk_snd_fx drives the forward and the replay through here.
//
// The desk plays every unit-1 click, beep and loop through SIX audio components on AanalogDScreenTest_C:
// audio_coordKeyPress and audio_coordFail (one-shots with preset cues), audio_coordButtonSound and
// audio_coord_pingSound (SetSound+Play channels behind the playButtonSound / playPingSound helpers), and corrds_loop
// and audio_coord_pingLoop (loops driven by SetActive / Activate); a seventh, deny, is the refiner's refusal, a
// one-shot its Activate fires (analogDScreenTest.cpp :9766, :9836, :9897). Every call site dispatches
// EX_VirtualFunction on a NATIVE target, so the dispatch funnels through UFunction->Func and is catchable by the
// Func-patch (docs/coop-dispatch-visibility.md; the K2_DestroyActor precedent), NEVER by the ProcessEvent detour.
//
// The component INDEX (0..6) is a wire contract (protocol.h DeskSndComp); kCompNames in the .cpp is frozen in that
// order on both peers.

#pragma once

#include <cstdint>

namespace ue_wrap::desk_audio {

inline constexpr int kCompCount = 7;
inline constexpr int kFirstLoop = 4;  // indices 4/5 are the two loops; 6 is the refiner's deny

// Resolve the 6 component ObjectProperty offsets on the desk class, the
// AudioComponent Sound property, ActorComponent bIsActive, and the replay /
// hook-target UFunctions (AudioComponent:Play/SetSound, ActorComponent:
// SetActive, Activate). Piggybacks console_desk::EnsureResolved for the desk
// class + instance. The class part is class_ready's; the desk's components are read once a second until built. Game thread.
bool EnsureResolved();


// Deck playback: is `comp` the desk's signalSound, the unit-3 world-audible playback component? It
// is NOT part of the six-component DeskSndFx wire table -- its edges route to coop::deck_play_sync
// instead. Same cache lifecycle and liveness discipline as IndexOfComp (one re-resolve owner); a
// pointer collision with the whitelist would be logged at refresh, and there are seven distinct
// ObjectProperties, so one has never been seen.
bool IsSignalSound(void* comp);

// Dev self-test: reflected Activate(bReset=true) / Deactivate on the desk's signalSound, dispatched
// UNGUARDED so the Func-patch seam sees an organic edge and the whole chain -- patch, routing,
// classify, wire -- can be exercised without a person at the desk.
bool SelfTestSignalSound(bool on);

// Index of `comp` in the 6-comp whitelist of the CURRENT desk instance, or
// -1. Refreshes the cached pointers when the desk instance changed (level
// reload). O(6) pointer compares on the hot path -- safe deep inside the
// Func-patch callback (no engine calls when the cache is warm).
int IndexOfComp(void* comp);

// Read the comp's current Sound cue SHORT NAME (ASCII) into out (cap incl.
// NUL). False when unresolved / no sound / name longer than cap-1 (caller
// drops with a WARN -- never truncate a wire identity).
bool ReadCueName(void* comp, char* out, int cap);

// Ground-truth loop state (ActorComponent bIsActive) for the join re-assert.
bool ReadLoopActive(int compIdx, bool& outActive);

// Mirror replays (reflected dispatch -- runs ProcessEvent->Invoke->Func, so
// the caller MUST hold the coop-side wire-apply guard to kill the echo).
// ReplayPlay resolves the cue by short name (per-name cache; FindObject walk
// only on a cache miss) and does SetSound(cue)+Play(0) -- the exact native
// helper shape. ReplaySetActive(idx, on): ON -> SetActive(true,true) (all
// measured native ON sites use reset semantics), OFF -> SetActive(false,false).
bool ReplayPlay(int compIdx, const char* cueName);
bool ReplaySetActive(int compIdx, bool on);
// A one-shot fired as the native site fires it: Activate(bReset=true), the component's own sound.
bool ReplayActivate(int compIdx);

// Component `compIdx`'s AttenuationSettings (the falloff a play starts with) set to `att`, null allowed, the value it held
// in `prev`. True when it was written; false (prev null) when the desk is unresolved or the property did not resolve. The
// caller puts `prev` back with the same call.
bool SwapAttenuation(int compIdx, void* att, void*& prev);

// The desk's component `compIdx` as the cache holds it; null when the desk is unresolved or dead.
void* Component(int compIdx);

// Session-end / level-change cleanup of the instance-pointer cache (class
// offsets and UFunctions persist -- they are engine/class-level).
void ResetCache();

}  // namespace ue_wrap::desk_audio
