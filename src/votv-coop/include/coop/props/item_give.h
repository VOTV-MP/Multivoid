// coop/props/item_give.h -- one item of a class into this player's hands: into the inventory by the game's own verb, or at
// the feet when that is full. A guest's lane calls it to give back what the host did not take, or to hand over what the
// host granted. The class name is from the caller's own table, never from a wire (ue_wrap/actors/item_spawn). Game thread.

#pragma once

#include <cstdint>

namespace coop::item_give {

enum class Given : uint8_t {
    Pocketed,   // in the inventory
    AtFeet,     // a full inventory: at the feet, its key parked, so it crosses to the host as the player's own drop does
    NotMade,    // no player, or the item could not be made
};

Given ToLocalPlayer(const wchar_t* cls);

}  // namespace coop::item_give
