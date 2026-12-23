// coop/player/player_profile_sets.h -- the profile store's file work where a set meets a save name again:
// a save of the world written under another name, and a new save taking a name. On places the caller
// names, so the boot selftest runs it on scratch folders. Defined in player_profile_store.cpp.
//
// Co-located with the two units that use it.

#pragma once

#include "coop/player_data/slot_move.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::player_profile_store::sets {

struct Places {
    coop::player_data::MoveItem row;  // MoveRow()'s: the two places and what a set's files are
    coop::player_data::MoveSeams seams;
    std::wstring lockScope;           // a selftest's own lock names
    bool quiet = false;               // a selftest's: nothing is logged
};

// The folder of one slot's set by the root rule, empty when the name is not one folder's or the mod has
// no folder.
std::filesystem::path Dir(const Places& at, const std::wstring& slot);

// The set that stands under `setSlot` ("" = the world has no known file) follows a save written to
// `written`: copied into the player data folder under that name, whatever the mod's folder holds there,
// which is set aside whole. A profile set aside as unreadable goes with it, over nothing and holding
// nothing back. False leaves the set where it was, for the next save.
bool Follow(const Places& at, const std::wstring& setSlot, const std::wstring& written);

// The name `slot` is a new save's: the set files under it are removed at both places. When the name's
// lock is not got in `waitMs`, nothing is removed and both folders are set aside; an old one that cannot
// go is marked over, so it is left and not read. Returns the files removed.
size_t Forget(const Places& at, const std::wstring& slot, uint32_t waitMs);

}  // namespace coop::player_profile_store::sets
