// coop/props/super_physgun_guard.h -- a super physgun outside Sandbox is removed, and closes nobody's game.
//
// prop_physgun_s_C's BeginPlay calls lib_C::End, the game's own close, when the gamemode's hasWeapon is false (no
// Sandbox, no developer key). In a session each peer makes its own copy of a prop, so one gun closed the game of every
// peer that had it. The End is refused at the script gate on every peer, in a session alone, and the gun destroyed
// once its BeginPlay has returned; a chat line says why. An End from anything else is not this module's.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::super_physgun_guard {

// Cache the session and register the watch on lib_C::End, once.
void Install(coop::net::Session* session);

// How many guns' Ends were refused here, for the drill. Game thread.
uint32_t Refused();

}  // namespace coop::super_physgun_guard
