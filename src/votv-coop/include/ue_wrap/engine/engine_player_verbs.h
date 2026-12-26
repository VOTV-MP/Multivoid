// ue_wrap/engine/engine_player_verbs.h -- the verbs that hurt, swing for, burn or disarm a player pawn, called as the
// game's own Blueprints call them: `addDamage` (the int_objects interface's hit, which the pawn answers with its
// damage, and with a punch when the hit is hard and has a source), `punch` (a knock-down: ragdoll, then the damage),
// `attack` (the melee swing), the verbs of the player's fire, `ignite` and `extinguishFire`, `forceDrop` and
// `simulateDrop`, and `kill`.
// Engine-wrapper layer (principle 7): each call marshals one UFunction call, with no gameplay, network or coop
// state. Game thread. Implementation: src/ue_wrap/engine/engine_player_verbs.cpp.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::hit_result { struct Hit; }

namespace ue_wrap::engine {

// mainPlayer_C::addDamage(actor, damage, hit, impact, skipSetting) on `player`. `actor` is the hit's source (null
// is a hit with no source); `hit` is passed as a default hit result and `skipSetting` as false, neither of which
// the body reads. False when the player is not live, the function does not resolve, or the call faulted.
bool InvokeAddDamage(void* player, void* actor, float damage, const FVector& impact);

// mainPlayer_C::punch(fullBody, boneImp, bn1, damage, damageLocation) on `player`. `boneName` names the bone the
// punch lands on (null is the name None). False as for InvokeAddDamage.
bool InvokePunch(void* player, const FVector& fullBody, const FVector& boneImp, const wchar_t* boneName,
                 float damage, const FVector& damageLocation);

// mainPlayer_C::attack(bool& hit, FHitResult& OutputPin) on `player`: a real melee swing (it traces and can hit), the
// out parameters ignored. False when the player is not live, the function does not resolve, or the call faulted.
// Game thread.
bool InvokeMainPlayerAttack(void* player);

// The same swing, with its out parameters read after the call: `hitOut` the `hit` flag, `struckOut` the `OutputPin`
// FHitResult (what the swing's own trace struck; empty when the struct does not resolve). Either may be null.
bool InvokeMainPlayerAttack(void* player, bool* hitOut, hit_result::Hit* struckOut);

// mainPlayer_C::ignite(fuel) on `player`: lights the player, keeping the larger of `fuel` and the burn timer it
// already has. False when the player is not live, the function does not resolve, or the call faulted. Game thread.
bool InvokeMainPlayerIgnite(void* player, float fuel);

// mainPlayer_C::extinguishFire() on `player`: the game's own end of a fire (the timer, the burning list, isBurning).
// False as for InvokeMainPlayerIgnite. Game thread.
bool InvokeMainPlayerExtinguishFire(void* player);

// mainPlayer_C::forceDrop() on `player`: the hand lets go of what it holds, an empty hand does nothing. False as for
// InvokeMainPlayerIgnite. Game thread.
bool InvokeMainPlayerForceDrop(void* player);

// mainPlayer_C::simulateDrop(dontWakeup, place, dontCollect) on `player`: the drop the drop key and the inventory run,
// of whatever the hand holds; `place` puts it where the player points. False as for InvokeMainPlayerIgnite. Game thread.
bool InvokeMainPlayerSimulateDrop(void* player, bool dontWakeup, bool place, bool dontCollect);

// mainPlayer_C::kill() on `player`: the game's own death, a ragdoll with the dead flag set and the health left as it is.
// The body does nothing on a player already dead or still protected from its spawn. False as for InvokeMainPlayerIgnite;
// true says the call ran, not that the player died. Game thread.
bool InvokeMainPlayerKill(void* player);

}  // namespace ue_wrap::engine
