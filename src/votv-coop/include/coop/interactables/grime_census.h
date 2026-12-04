// coop/interactables/grime_census.h -- the grime lane's key census, said once per world as its first full index pass ends.
// Twins at one 2 cm place share the place's key by design (coop/interactables/grime_sync), so the census counts the places
// that hold more than one decal and says, for each, what values its decals hold: a stroke that ends the dirtier of two
// decals on one key while the cleaner lives is the only case the shared key can get wrong. DEV reads only; game thread.
// Below it, the measure of the bind key the grime twin fix would use (the grime_key_measure row).

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::grime_census {

// One decal the pass found: its key, its actor, whether the actor still stood when the pass ended and its location's float bits.
struct Decal {
    const std::wstring* key;
    void*               actor;
    bool                live;
    uint32_t            x, y, z;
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

// ---- the bind key's measure: the grime_key_measure row, every `grime-key:` line. DEV, game thread; each call below does nothing
// while the row is off. ------------------------------------------------------------------------------------------------------

// Whether the grime_key_measure row is set.
bool Measuring();

// A FULL pass's found decals: the digest of their (class hash, location bits); on a world's first full pass also the twin
// groups (decals of one class at one place), those whose actor rotation or scale differ, and the decals outside the persistent
// level. Also the stream-outs still waiting for their decal's return.
void MeasurePass(const std::vector<Decal>& decals, bool firstOfWorld);

// The host's connect snapshot for `peerSlot`: the digest of the index at that moment. `each` calls `add` once for every decal
// the index holds; it runs only while the row is set, under the index's lock.
void MeasureEdge(int peerSlot, void (*each)(void (*add)(void*)));

// A grime decal ended by a stream-out at the place whose bits are given; `actor` is null when its slot no longer held it.
void MeasureStreamOut(void* actor, uint32_t x, uint32_t y, uint32_t z);

// A spill word's decal: the host's at its send (`host`), a client's at the decal it made or the one it found already here (`via`).
void MeasureBirth(void* decal, bool host, const char* via);

// What the measure has counted since the process began: the stream-outs, the returns of a streamed-out decal (and how many of them
// at the very bits it left), and the full passes that read them.
struct Tally {
    uint32_t streamedOut = 0, restream = 0, equal = 0, fullPasses = 0;
};
Tally Tallies();

}  // namespace coop::grime_census
