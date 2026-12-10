// coop/player/peer_ragdoll_asset.h -- the physics asset a fallen peer's own body simulates on: the game's
// kerfurOmegaV1_Physics, corrected in memory (the chest-pelvis joint's frame, every joint's collision off, linear motion
// locked, hard anatomical limits by bone kind) and kept alive for the session by a GC pin. The correction changes the
// game's loaded object in memory and writes no file (principle 1).
//
// PrepareForSession loads and checks it, once per world, at the two seams a world becomes ready (the client's world-ready
// fan-out and the host's settle). The asset may outlive a world, patched, so the patch is idempotent: it refuses only an
// asset that is not the orphan's shape (a game update; one [Error]) and otherwise writes the rows' values whole, so a
// changed row applies at the next world. Prepared never loads: it answers the pinned object, or null when none is ready.
//
// The module also holds the rows a rise reads, resolved once (PrepareForSession is the first caller) and again at each
// row's change notification, so a rise reads memory and scans no ini: the follow's tuning rows and the plush-style row.
//
// Game thread only.

#pragma once

#include <cstdint>

namespace coop::peer_ragdoll_asset {

// The body follow's ragdoll_follow_* rows as they read now (peer_ragdoll_follow copies them at each rise, so a changed row
// applies from the next fall).
struct FollowRows {
    float tauS, maxCms, deadCm, deadCms, wakeCm, restCms, warpCm;
    uint64_t restMs;
};
const FollowRows& FollowTuning();

// The world.ragdoll_plush row as it reads now (the host's value on a client): the display style a fall's edge captures.
bool PlushStyle();

// Load the asset, check its shape, write the patch from the rows as they read now (whatever form the asset is in), read it
// back, then pin it. A second call in the same world, with the pin held, does nothing.
void PrepareForSession();

// The pinned, patched asset; null when PrepareForSession did not succeed in this world, or the world has changed since.
// Never loads and never writes.
void* Prepared();

}  // namespace coop::peer_ragdoll_asset
