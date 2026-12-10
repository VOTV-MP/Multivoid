// coop/interactables/grime_sync.h -- the substrate of the surface grime lane (Agrime_C::process, the wall, ceiling and floor
// dirt), on ReliableKind::GrimeState. Gameplay layer (principle 7): the scan hub's pass over every grime decal, the watches on
// the two verbs that lower a decal's dirt, the save replay's watch and the lane's tallies; engine reads through ue_wrap::grime
// and reflection.
//
// What a decal is on the wire is the host's element for it (coop/interactables/grime_decal_host): every change names the
// decal's element id (GrimeChange). This module hands the host what its pass found, and the host the falls the verbs make
// (a sponge stroke, the rain, the wall fixer's repair of a crack, read before and after their bodies on the script gate); a
// verb that takes the process below zero destroys the decal inside the Blueprint, and the engine's end of play says so
// (coop/element/death_seam).

#pragma once

#include "coop/interactables/grime_decal_wire.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::grime_sync {

// A decal a scan-hub pass found. The hub slices the pass, so the engine reads of a decal the role has not met (its place, its
// class and its turn: three reflected calls) are made as it is matched, a slice at a time, and the pass's end only uses them. A
// decal's place never changes, so a decal the role already holds is not read again (`named` false).
struct FoundDecal {
    ue_wrap::CachedObjRef ref;
    coop::grime_decal_wire::PlaceKey key{};
    float q[4] = {0.f, 0.f, 0.f, 1.f};   // the actor's rotation as RotatorToQuat gave it, not yet normalized
    bool named = false;
};

// Reads `decal`'s place (class hash and location bits) and turn into `out` and sets `out.named`; false when its location does not
// read. An unread rotation is the zero rotator, the identity. Game thread.
bool NamePlace(void* decal, FoundDecal& out);

// A fall smaller than this is not a fall: the process changes in wipe steps, and a step can be smaller than the epsilon, so
// falls are measured against the last value told and small ones add up.
inline constexpr float kProcessEps = 0.0005f;

// Store the session pointer, start the host's lane and register with the scan hub. Idempotent. Game thread.
void Install(coop::net::Session* session);

// Per-tick: install the lowering verbs' watches and the save replay's until they take, and run the host's lane. Call every
// net-pump tick on the game thread.
void Tick();

// A grime decal that has just spawned (the spill lane's fallen-leaves seam hands it over): its element is made now, so its
// end is told however soon it comes, and announced when its word is sent. Game thread.
void IndexNow(void* decal);

// The host's end funnel counts a decal's end: `streamedOut` ends are counted apart from destroys. Inside a save replay's window
// (from its begin to three passes after it) each end is also counted as lowered. Game thread.
void CountEnd(bool streamedOut);

// The scan passes begun so far, and the number of the latest pass that ended (a pass that began after a moment has finished when
// the second is above the first read at that moment). Game thread.
uint32_t PassBeginSeq();
uint32_t CompletedPassBegin();

// DEV-DRILL ONLY: what the lane has done in this process, read by the drills that judge it. `replays` counts the save
// replays it saw begin (the gamemode's loadObjects, which it sees only while something holds the script gate), `passes`
// the passes completed in the world generation `passGen` since its first or the last replay, `lowered` the ends counted
// inside a replay's window, `endsSent` the destroy ends of decals the host's funnel took and `streamedEnds` its stream-out
// ends. Any thread.
struct Tally {
    uint32_t replays;
    uint32_t passes;
    uint32_t lowered;
    uint32_t endsSent;
    uint32_t passGen;
    uint32_t streamedEnds;
};
Tally Tallies();

}  // namespace coop::grime_sync
