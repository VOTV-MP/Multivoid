// coop/interactables/server_farm.h -- the signal servers as every lane names them: a box by an id that is the same on
// every peer, over the live farm of ue_wrap/devices/serverbox.
//
// The id is 32 bits of the hash of the box's save key, lower-cased, since a name compares without case and each process
// keeps its own casing. 0 is no id. A box with no key has none, and two live boxes of one id have none either, so
// neither is in any message. The farm is read anew at each call, because a respawn, a late link or a removal changes it;
// only the id of a name is kept. Game thread, but for the pure rules at the end.

#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace coop::server_farm {

struct Box {
    void*    box = nullptr;
    uint32_t id = 0;
};

// Replace `out` with every live box that has an id.
void Read(std::vector<Box>& out);

// The box's id; 0 for what is no box of the farm, or a box that has none.
uint32_t IdOf(void* box);

// The live box of that id, or null.
void* ById(uint32_t id);

// The same in a farm already read, for a message that names many boxes.
void* In(const std::vector<Box>& farm, uint32_t id);

// ---- the pure rules --------------------------------------------------------------------------------------------

// The id of a save key; 0 for an empty key and for "None".
uint32_t IdOfKey(const std::wstring& key);

// Drop from `boxes` every box with no id and every box of an id that two of them hold, keeping the order of the rest.
// Returns the doubled ids that `said` did not hold yet, and adds them to it.
std::vector<uint32_t> KeepNamed(std::vector<Box>& boxes, std::set<uint32_t>& said);

// The boot selftest of the rules above (server_farm_selftest.cpp): run on the first call and kept.
bool RunSelftest();

}  // namespace coop::server_farm
