// coop/player/player_profile_sets.h -- the profile store's file work where a set meets a save name again:
// a save of the world written under another name, and a new save taking a name. On a folder the caller
// names, so the boot selftest runs it on scratch folders. Defined in player_profile_store.cpp.
//
// Co-located with the two units that use it.

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

namespace coop::player_profile_store::sets {

// A folder of slots, one folder per save name.
struct Slots {
    std::filesystem::path folder;  // "" = the mod has no folder
    std::wstring lockScope;        // a selftest's own lock names
    bool quiet = false;            // a selftest's: nothing is logged
};

// The folder of one slot's set, empty when the name is not one folder's, the mod has no folder, or the folder is
// left alone.
std::filesystem::path Dir(const Slots& at, const std::wstring& slot);

// Whether a new save could neither empty the folder nor set it aside: this process reads and writes nothing there.
bool LeftAlone(const Slots& at, const std::wstring& slot);

// The set that stands under `setSlot` ("" = the world has no known file) follows a save written to
// `written`: copied under that name, and what the name held of another world removed. A profile set
// aside as unreadable goes with it, over nothing and holding nothing back. False leaves the set where it
// was, for the next save.
bool Follow(const Slots& at, const std::wstring& setSlot, const std::wstring& written);

// The name `slot` is a new save's: the set files under it are removed. When another game hosts the name
// nothing is removed and the folder is set aside under `<name>.kept-<time>`. A folder that keeps a file it cannot
// remove, or cannot be set aside, is left alone from then on, until a later new save of the name clears it. Returns
// the files removed.
size_t Forget(const Slots& at, const std::wstring& slot);

}  // namespace coop::player_profile_store::sets
