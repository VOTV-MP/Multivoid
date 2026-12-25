// ue_wrap/engine/body_lock.h -- a simulating body held at its pose by the engine's own axis lock.
//
// The lock is a joint between the body and the world, made at the pose the body has at the call. The body goes on
// simulating, so whoever asks "does it simulate" hears yes, while neither gravity, a neighbour nor another joint moves it.
// Moving the component does not move the joint: after a new pose the lock is made anew. The six lock bits and the mode are
// the body's own settings; what they were is given back at the unlock. Not for a skeletal mesh. Game thread.
// A copy held so diverges from MTA, whose non-syncer's copy runs free toward its targets
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientVehicle.cpp:3716): a joint settles differently in two simulations.

#pragma once

#include <cstdint>

namespace ue_wrap::engine {

// A body's lock settings as they stood before the first lock.
struct BodyLockSaved {
    uint8_t mode = 0;
    uint8_t bits = 0;  // the six flags, X Y Z of the translation, then of the rotation
};

// The settings of `component`'s body now. False when they did not resolve.
bool ReadBodyLock(void* component, BodyLockSaved& out);

// All six axes locked where the body stands; called again, the joint is made anew there. False when nothing was called.
bool LockBody(void* component);

// The settings given back, the joint gone with them.
bool UnlockBody(void* component, const BodyLockSaved& saved);

}  // namespace ue_wrap::engine
