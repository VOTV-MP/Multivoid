// coop/items/player_profile_convert.h -- the HOST brings a stored profile of an older version to the current one, once,
// when its player joins. A version 3 holds a container's GObjStack index where a version 4 holds its contents: the host
// reads the slot it names, when nothing else of the hosted world claims that slot, else the container comes back empty.
// A version 1 (the save-side projection) keeps the worn and held items and nothing inside them. A private header of
// coop/items/player_inventory_sync.cpp and its sibling (src tree, not include/). Game thread.

#pragma once

#include "coop/items/player_profile.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::player_profile_convert {

enum class Stored {
    Current,     // already the current version; the bytes are untouched
    Converted,   // the bytes are now the current version
    NotYet,      // the hosted world has not listed its containers, or the old file could not be kept: ask again
    Unreadable,  // no version this build reads, or past the byte bound even with every container empty
    Newer,       // written by a newer build: its files are to stay as they are
};

// The GObjStack slot each converted container of a profile took.
using Taken = std::unordered_map<const ue_wrap::save_record::SaveRecord*, int32_t>;

// A container that came back empty: the slot it named, or that the profile did not fit with its records.
struct Lost {
    std::wstring className;
    int32_t slot = -1;
    bool didNotFit = false;
};

// The last resort for a profile past `bound` bytes: the container whose records serialize largest comes back empty, then
// the next, its slots and those inside it given back out of `taken`, each added to `lost`. False when it is past the
// bound with every one empty. Reads nothing but its arguments.
bool FitBytes(coop::player_profile::Profile& p, size_t bound, Taken& taken, std::vector<Lost>& lost);

// The stored `blob` of `guid`, as the store gave it, brought to the current version. `emptied` is the number of
// containers that came back empty, which the guest is owed the word of; when any did, the store keeps the old profile
// beside the new one. While it cannot, the answer is NotYet, the conversion run again 5 s later at the earliest.
Stored BringUp(const std::string& guid, std::vector<uint8_t>& blob, int& emptied);

// The containers emptied for `guid` that no push has carried to them yet, at most 255; Told when one has.
uint8_t Untold(const std::string& guid);
void Told(const std::string& guid);

// Another world is hosted: the slots the profiles converted in the last one took are no claim in it.
void ForgetWorld(uint32_t serial);

}  // namespace coop::player_profile_convert
