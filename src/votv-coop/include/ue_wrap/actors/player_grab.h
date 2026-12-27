// ue_wrap/actors/player_grab.h -- the local player's grip on an actor, made by the game's own verbs.

#pragma once

#include <cstdint>

namespace ue_wrap::player_grab {

// The game's pickupObject returns before its grip unless the player looks at something, which a puppet never does. While
// this stands `player` looks; its end leaves `isLookingAt` and `justDropped` as they were (a justDropped left set would make
// the next tap of the use key drop nothing). Inert for a player whose class has not the two. Game thread.
class LookScope {
public:
    explicit LookScope(void* player);
    ~LookScope();
    LookScope(const LookScope&) = delete;
    LookScope& operator=(const LookScope&) = delete;
    bool ok() const { return base_ != nullptr; }

private:
    uint8_t* base_ = nullptr;
    bool looked_ = false, justDropped_ = false;
};

// Whether `player`'s grip holds `actor`'s root component: the held component says so, where grabbing_actor is written before
// the grip and proves nothing. Game thread.
bool Grips(void* player, void* actor);

// Puts `actor` into `player`'s hand with pickupObjectDirect. True when the grip holds the actor's root component;
// otherwise the game's dropGrabObject is called and the answer is false. Game thread.
bool PickUpIntoHand(void* player, void* actor);

}  // namespace ue_wrap::player_grab
