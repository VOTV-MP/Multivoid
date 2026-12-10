// coop/interactables/grime_census.h -- the grime lane's place census, said once per world as its first full pass ends. Decals
// stand up to six to a place on the rig's save (the measured peak, client_sponge); a decal's identity is its element
// (coop/interactables/grime_decal_host), and this census only counts, for its own report, the places that hold more than one
// decal and says what values their decals hold: a stroke lowers every cleanable decal in its sphere, each by its own class's
// strength, so decals at one place differ. DEV reads only; game thread. Below it, the measure of the bind key (class and the
// location's float bits, the grime_key_measure row).

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::grime_census {

// Says `grime: key census -- ...`, then one line for each place that holds more than one decal (its key, and each decal's class
// and value), then a summary of how many such places there are and how many of them hold values more than 0.5 apart.
// `decals` are the live decals of a full pass; a place is a class and its location's float bits. It reads every decal's place by
// a reflected call, so the lane calls it only under the grime_log row. Game thread.
void Report(const std::vector<void*>& decals);

// ---- the bind key's measure: the grime_key_measure row, every `grime-key:` line. DEV, game thread; each call below does nothing
// while the row is off. ------------------------------------------------------------------------------------------------------

// Whether the grime_key_measure row is set.
bool Measuring();

// A FULL pass's live decals: the digest of their (class hash, location bits); on a world's first full pass also the twin
// groups (decals of one class at one place), those whose actor rotation or scale differ, and the decals outside the persistent
// level. Also the stream-outs still waiting for their decal's return.
void MeasurePass(const std::vector<void*>& decals, bool firstOfWorld);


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
