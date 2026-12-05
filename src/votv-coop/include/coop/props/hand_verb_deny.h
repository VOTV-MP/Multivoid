// coop/props/hand_verb_deny.h -- the refusal cue of a hand verb the host refused: the game's own use_deny, played for the
// asker alone. The camera's print and the tape's repair (coop/props/photo_sync, coop/props/tape_sync) share it.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::hand_verb_deny {

// HOST: the sound mainPlayer's useAction plays when a use is denied (mainPlayer.cpp:2311, use_deny, 2D, volume 1), made
// inside `slot`'s requester-feedback scope so that machine plays it and the host does not. Nothing plays unless the
// scope's seams stand, the slot is world-ready and the cue is loaded (a cue not loaded is said once). Game thread.
void Deny(coop::net::Session& s, uint8_t slot);

}  // namespace coop::hand_verb_deny
