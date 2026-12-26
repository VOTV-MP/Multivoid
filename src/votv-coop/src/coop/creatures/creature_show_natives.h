// coop/creatures/creature_show_natives.h -- the engine natives by which a creature shows something: their fact rows,
// the parameters each names and their pre hooks. What a call means is creature_show_host's. Src-local, coop layer; game
// thread.

#pragma once

#include <cstdint>

namespace coop::creature_show_natives {

// The verbs from kAudioPlay on run on a component. The others name their owner in a parameter; kSoundOn's and
// kEmitterOn's is its caller, and the parameter is the component it hangs on.
enum Verb : int {
    kPlayAt, kSpawnSoundAt, kEmitterAt, kMontage, kSoundOn, kEmitterOn, kPlayFlat, kAudioPlay, kAudioSetSound,
    kAudioStop, kActivate, kDeactivate, kSetActive, kVerbs
};

enum Param : int {
    kOwner, kAsset, kPlace, kTurn, kScale, kVolume, kPitch, kAtten, kPosition, kSection, kReset, kRule, kSocket,
    kNewActive, kParams
};

// A call of `verb`: `context` is the object it runs on, `caller` the object whose code made it.
using CallFn = void (*)(int verb, void* context, void* caller, const uint8_t* parms);

// Install what is not in yet, disarmed, and take `on`, which a hook calls while the gate's chain bits carry `shownBit`.
// Returns the number of natives that are hooked.
int Install(CallFn on, uintptr_t shownBit);

// Arm or disarm every hook that is in.
void SetArmed(bool armed);

// Where each Param of `verb`'s function sits in its parameters, -1 for one it does not have.
const int32_t* ParamsOf(int verb);

}  // namespace coop::creature_show_natives
