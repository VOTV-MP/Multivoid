// coop/dev/hand_blast_red.h -- [dev] the red arms of a held item's blast (the hand_blast_red row), read by the product code
// they break (coop/world/explosion_request, coop/props/prop_act_touch). Each makes the request_hand arms of explosion_drill say
// FAIL. Off in play.

#pragma once

#include <cstdint>

namespace coop::dev::hand_blast_red {

enum class Red : uint8_t {
    Off,
    Ask,    // CLIENT: the blast of an item in the hand is not asked of the host
    Judge,  // HOST: the judge asks the hand for an item it never holds
    Copy,   // HOST: a copy in another player's hand runs its fuse out (request_hand_relit, _antique: a second blast)
};

bool Is(Red r);

}  // namespace coop::dev::hand_blast_red
