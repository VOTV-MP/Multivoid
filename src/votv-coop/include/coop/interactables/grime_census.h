// coop/interactables/grime_census.h -- the grime lane's key census, said once per world as its first full index pass ends.
// Twins at one 2 cm place share the place's key by design (coop/interactables/grime_sync), so the census counts the places
// that hold more than one decal and says, for each, what values its decals hold: a stroke that ends the dirtier of two
// decals on one key while the cleaner lives is the only case the shared key can get wrong. DEV reads only; game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::grime_census {

// One decal the pass found: its key, its actor and whether the actor still stood when the pass ended.
struct Decal {
    const std::wstring* key;
    void*               actor;
    bool                live;
};

// What the lane knows of its keys: the wire's key length, the longest key ever made, the keys refused for their length
// and the spawn-time decals kept out of the index for a live twin.
struct Limits {
    size_t   wireChars;
    size_t   longestEver;
    uint32_t refused;
    uint32_t spawnTwins;
};

// Says `grime: key census -- ...`, then the summary `grime: <t> multi-decal keys, <d> of them with differing values (> 0.5
// apart)` and, under the grime_log row, one `grime: key <k> holds <n>: <class>=<value>, ...` line for each key that holds
// more than one decal. Game thread.
void Report(const std::vector<Decal>& decals, const Limits& limits);

}  // namespace coop::grime_census
