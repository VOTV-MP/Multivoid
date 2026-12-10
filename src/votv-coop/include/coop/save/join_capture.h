// coop/save/join_capture.h -- what the host records in the instant it cuts a joiner's world.
//
// The join's save is a photograph of the live world, cut at one instant while the host plays on. Every baseline the
// join's reconcile reads is taken in that same breath, by whoever owns it; this is the one call that takes them all, so
// save_transfer holds the cut and each lane holds its own record. Live-capture path only: the stale fallback leaves each
// one empty and the divergence sweep keeps full responsibility for that join. Game thread.

#pragma once

namespace coop::join_capture {

// HOST: slot `peerSlot`'s world was just captured live. Takes the props' keyed baseline, the anchored hooks, the building
// pieces, the garden hoses, the meadow, signal, email and download-arm seeds, the board pictures' revisions, and runs the dev drills that act right after the cut.
void TakeAtCut(int peerSlot);

// HOST: slot `peerSlot`'s join falls to the stale fallback and takes no capture (the board pictures' revisions are then those of the
// last disk save). A record an earlier capture of this slot
// left is dropped, so the join keeps none and is told nothing by it.
void NoteStale(int peerSlot);

}  // namespace coop::join_capture
