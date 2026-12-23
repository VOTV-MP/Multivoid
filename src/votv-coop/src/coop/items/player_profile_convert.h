// coop/items/player_profile_convert.h -- the HOST brings a stored profile of an older version to the current one, once,
// when its player joins. A version 3 holds a container's GObjStack index where a version 4 holds its contents: the host
// reads the slot it names, when nothing else of the hosted world claims that slot, else the container comes back empty.
// A version 1 (the save-side projection) keeps the worn and held items and nothing inside them. A private header of
// coop/items/player_inventory_sync.cpp and its sibling (src tree, not include/). Game thread.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop::player_profile_convert {

enum class Stored {
    Current,     // already the current version; the bytes are untouched
    Converted,   // the bytes are now the current version
    NotYet,      // the hosted world has not listed its containers: ask again
    Unreadable,  // no version this build reads, or more than a profile carries once converted
};

// The stored `blob` of `guid`, as the store gave it, brought to the current version. `emptied` is the number of
// containers that came back empty, which the guest is owed the word of.
Stored BringUp(const std::string& guid, std::vector<uint8_t>& blob, int& emptied);

// The containers emptied for `guid` that no push has carried to them yet, at most 255; Told when one has.
uint8_t Untold(const std::string& guid);
void Told(const std::string& guid);

// Another world is hosted: the slots the profiles converted in the last one took are no claim in it.
void ForgetWorld(uint32_t serial);

}  // namespace coop::player_profile_convert
