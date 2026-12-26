// coop/creatures/murderfur_hunt.h -- the host's murder kerfur hunts whichever player it finds (HOST).
//
// Its brain runs on the host alone and reads player 0 for the chase, the wheel, the steering and the stage 0 sight
// trace. Before each of its looks (its timer_detect, a second apart) this module gathers each connected player, asks
// coop/creatures/murderfur_target whom it hunts, and serves the kerfur that player through
// coop/creatures/served_player, so those reads answer that player's puppet. When its attack is about to aim at a
// player's body, that player becomes the target: the touch is the second way a new target is chosen. With no guest
// connected nothing is asked, traced or served, and the kerfur reads player 0 as in single player. Coop layer; game
// thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::murderfur_hunt {

// Register the watches on the kerfur's look and attack and take the session. Idempotent; safe every tick.
void Install(coop::net::Session* session);

// Drop the hunts of kerfurs that ended. Every pump tick; nothing to do with none.
void Tick();

// A peer left: a kerfur that hunted `slot` has no target until its next look chooses one.
void OnPeerLeft(uint8_t slot);

// Session end: the hunts are forgotten.
void OnDisconnect();

// [dev] The looks (timer_detect runs) seen since the process began, guest or none. Game thread.
uint32_t Looks();

// [dev] The slot `kerfur` hunts, -1 for none. Game thread.
int HuntedSlot(const void* kerfur);

}  // namespace coop::murderfur_hunt
