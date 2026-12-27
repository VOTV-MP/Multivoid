// coop/player/puppet_hold.h -- HOST: what a puppet's own grip lacks, for the things a guest carries in its puppet's hand (the
// trash clump, coop/player/puppet_carry_drive; the Erie, coop/creatures/erie_carry).
//
// The game's grip engages on an unpossessed puppet, on the puppet's own physics handle, but the player's tick, which gives
// the handle its target every frame, is off there. Steer makes that one call from the puppet's synced view. The held body
// stays in the solver on a force-limited spring, as in a player's own hand: what it is pushed into pushes back. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop { class RemotePlayer; }

namespace coop::puppet_hold {

// A held thing's rotation in its holder's view, a unit quaternion.
struct InView { float x = 0.f, y = 0.f, z = 0.f, w = 1.f; };

// `rot` in the frame of the view slot `slot`'s puppet has now; the view's own orientation when it has no puppet.
InView TurnInView(uint8_t slot, const ue_wrap::FRotator& rot);

// The handle moves its hold toward the target in its own component tick, which is turned on here. False with no handle.
bool StartHandle(uint8_t slot);

// The handle's target this tick: the puppet's camera + its view * the hold distance, turned with the view. `hold` is that
// point. False when the camera does not read, and the handle keeps its last target.
bool Steer(coop::RemotePlayer& rp, const InView& turn, ue_wrap::FVector& hold);

// The game's hard throw of `body`, just let go by `rp`'s puppet: `camFwd` * 15000 over its mass, floored at 10, plus the
// thrower's velocity. `camFwd` is a client's word: one that is no direction falls back to where the host sees the puppet
// aim. Returns the velocity given.
ue_wrap::FVector Throw(coop::RemotePlayer& rp, void* body, const ue_wrap::FVector& camFwd);

}  // namespace coop::puppet_hold
