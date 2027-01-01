// ue_wrap/world/greenfire.h -- standalone engine access for VOTV's green fire (greenfire_C, 0.9.0n).
//
// It counts the touches it has left in `exts`, from kTouches down: each `extinguishFire` takes one and shrinks the flame to what
// is left, and the one that takes the last plays its ending, which also removes the actor in its `spawner` (the level's
// greenFireSpawner_C, which made it). Game thread.

#pragma once

#include <cstdint>

namespace ue_wrap::greenfire {

inline constexpr const wchar_t* kClass = L"greenfire_C";
inline constexpr const wchar_t* kSpawnerClass = L"greenFireSpawner_C";
inline constexpr int32_t kTouches = 240;

// Whether `cls` is the green fire's class, by its name.
bool IsClass(void* cls);

// The touches the fire has left. False when `exts` did not resolve.
bool ReadTouches(void* fire, int32_t& out);

// The touches written, nothing drawn.
bool WriteTouches(void* fire, int32_t left);

// The game's own `extinguishFire`: one touch. False when it did not run.
bool Touch(void* fire);

// The fire's `spawner` set. False when it did not resolve.
bool SetSpawner(void* fire, void* spawner);

// The flame switched off and the actor's collision with it, and no ending played.
void Douse(void* fire);

}  // namespace ue_wrap::greenfire
