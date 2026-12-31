// coop/items/player_profile_convert.h -- the HOST brings a stored profile of an older version to the current one, once,
// when its player joins. A version 3 holds a container's GObjStack index where a version 4 holds its contents: the host
// reads the slot it names, when nothing else of the hosted world claims that slot, else the container comes back empty.
// A version 1 (the save-side projection) keeps the worn and held items and nothing inside them. A private header of
// coop/items/player_inventory_sync.cpp and its sibling (src tree, not include/). Game thread.

#pragma once

#include "coop/items/inventory_wait.h"  // OpenWait, a joiner's count
#include "coop/items/player_profile.h"
#include "coop/player/player_profile_store.h"  // Found and Why, what an ask answered and what a hold-back says

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::player_profile_convert {

enum class Stored {
    Current,     // already the current version; the bytes are untouched
    Converted,   // the bytes are now the current version
    NotYet,      // the hosted world has not listed its containers: ask again
    NotKept,     // the old file could not be copied first, so nothing replaces it: ask again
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
// beside the new one. While it cannot, the answer is NotKept, the conversion run again 5 s later at the earliest.
Stored BringUp(const std::string& guid, std::vector<uint8_t>& blob, int& emptied,
               std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

// BringUp's end, with `p` converted and `lost` what came back empty: when anything did, `keep` copies the old profile
// first, and while it cannot the answer is NotKept and `blob` stays as it was. Else `blob` becomes `p`: Converted.
Stored KeepThenWrite(const std::string& guid, coop::player_profile::Profile& p, const Taken& taken,
                     const std::vector<Lost>& lost, std::vector<uint8_t>& blob, int& emptied,
                     std::chrono::steady_clock::time_point now, bool (*keep)(const std::string& guid));

// What the host does after one ask for a joiner's stored profile; `stored` is read for Found::Yes alone.
enum class Step : uint8_t {
    GoOn,      // with what was found
    Wait,      // send nothing, ask again
    HoldBack,  // the bound is over: hold the player back for `why`
};

// The joiner's count. A profile that cannot be opened or cannot be copied counts against the host's bound; a usable one,
// or none at all, ends the count; one merely found does neither.
Step AfterAsk(coop::inventory_wait::OpenWait& open, coop::player_profile_store::Found found, Stored stored,
              std::chrono::steady_clock::time_point now, coop::player_profile_store::Why& why);

// The containers emptied for `guid` that no push has carried to them yet, at most 255; Told when one has.
uint8_t Untold(const std::string& guid);
void Told(const std::string& guid);

// Another world is hosted: the slots the profiles converted in the last one took are no claim in it.
void ForgetWorld(uint32_t serial);

}  // namespace coop::player_profile_convert
