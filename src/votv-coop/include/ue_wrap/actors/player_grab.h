// ue_wrap/actors/player_grab.h -- the local player's grip on an actor, made by the game's own verbs.

#pragma once

namespace ue_wrap::player_grab {

// Puts `actor` into `player`'s hand with pickupObjectDirect. True when the grip holds the actor's root component;
// otherwise the game's dropGrabObject is called and the answer is false. Game thread.
bool PickUpIntoHand(void* player, void* actor);

}  // namespace ue_wrap::player_grab
