// coop/world/spill_replay.h -- the host's records of the spills it sent, for a joiner and for an end. See coop/world/spill_sync.h.
//
// The host's world, replayed to every joiner: each kind has its own record and cap, so a bleeder's drops or a wind burst of
// leaves never push a spill, or another kind, out of a joiner's replay. The records are the host's alone and are kept while
// its session lives, with or without a client.

#pragma once

#include "coop/net/protocol.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <cstddef>

namespace coop::net {
class Session;
}

namespace coop::spill_sync {

// A leaf, the bleeding drops and the world's own marks (world blood and poo splats) each have a record beside the spills'.
enum class Rec { Spill, Leaf, Blood, World };

// HOST: every spill it sent, for its end and a joiner. CLIENT: every host spill made here, for this player's wipe.
struct Sent {
    ue_wrap::CachedObjRef decal;
    coop::net::SpillPayload p{};
};

constexpr size_t kMaxSpills = 512;       // the host's spills kept for a joiner
constexpr size_t kMaxLeaves = 512;       // the host's fallen leaves kept for a joiner
constexpr size_t kMaxBlood = 512;        // the host's bleeding drops kept for a joiner
constexpr size_t kMaxWorldMarks = 512;   // the host's world blood and poo splats kept for a joiner: the cap of every other record here, whose
                                         // replay of 512 words of 92 bytes a joiner already takes

// HOST: `decal` and its word, kept in the record of `which`; a record at its cap loses its oldest row. Game thread.
void Keep(void* decal, const coop::net::SpillPayload& p, Rec which);

// HOST: the fallen leaves whose decal has ended leave their record unsaid: a leaf's end is the grime lane's.
void ForgetEndedLeaves();

// HOST: each spill, bleeding drop and world mark whose decal has ended is said gone to the world-ready clients and leaves its
// record; with no client connected it leaves unsaid.
void SayEndedRows(coop::net::Session& s);

// DEV-DRILL ONLY: whether a row of the spill, bleeding-drop or world-mark records holds `decal`, so that SayEndedRows says its
// end to the clients once it ends (a leaf's goes by the grime lane). Game thread.
bool SaysEndOf(void* decal);

// HOST: every live row of the records again to the joiner in `slot`, as a replay (no splash), and says how many.
void ReplayTo(coop::net::Session& s, int slot);

// The live rows a joiner is sent now (the blood and world records not at all on the red arm blood_replay_off).
size_t ReplayableRows();

// The rows the four records hold, live or not.
size_t RowsKept();

// A world change or the end of the session: the records go.
void ClearRecords();

}  // namespace coop::spill_sync
