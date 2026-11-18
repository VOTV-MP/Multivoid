// coop/building/building_join.h -- the join's explicit deletes for building pieces.
//
// A joiner's world is a photograph of the host's, cut at one instant while the host plays on. A piece the host loses
// between the cut and the joiner's ready edge stands in the joiner's world and not in the host's, and a list the host
// sends could not say so by leaving it out. So the keys and places of the pieces the host's world held at the cut are
// kept per slot (CaptureJoinPieces), and at the slot's connect replay each one the host's world no longer holds is
// named gone, to that slot alone (SendJoinGone): the shape of hook_retrieve's join answer. Both sets come from walks of
// the world, never from element rows, and a key counts as held when a live piece carries it now or carried it when the
// host made its row. Of the pieces that share a key, the held ones are paired with the captured ones nearest first, and
// the one left over is named by its key and place. A walk that cannot answer sends nothing.
// On the joiner a `gone` destroys its copy of the piece with the nail's drop suppressed: a nail's ReceiveDestroyed
// spawns its nailDrop, a nail the host never made. The scope covers the whole destroy call.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::building_join {

// HOST, the capture instant (save_transfer, beside hook_retrieve::CaptureJoinHooks): the keys and places of the pieces the
// world holds now, kept for `slot`. Only a live capture takes it; a join on the stale fallback keeps none and gets no gones.
void CaptureJoinPieces(int slot);

// HOST, the slot's connect replay, inside the snapshot scope and before the host enrols its rows: each captured key no
// live piece holds is sent gone to `slot`. Consumes the capture once a walk of the world has answered; a walk that cannot
// answer keeps it for the next replay. A cut is stamped with the world it was taken in; one read after the world changed
// names nothing gone and is dropped.
void SendJoinGone(int slot);

// A peer left, or its join fell to the stale fallback: the pieces kept for its slot go, so no earlier capture is read
// against a world it does not describe.
void ClearJoinPieces(int slot);
// The session ended: every slot's kept pieces go.
void OnSessionEnd();

// What DestroyPiece did. A nail, or a wall whose nails go with it, is destroyed only while the watch on nail_C's
// ReceiveDestroyed is live, since without it the destroy would spawn the nail's drop: while the watch has not settled the
// piece waits (WaitsOnWatch), and one whose watch settled dead is left standing (WatchDead).
enum class Destroy : uint8_t { Done, Failed, WaitsOnWatch, WatchDead };

// CLIENT: the host's `gone` for this copy. Destroys it with the nail drop suppressed.
Destroy DestroyPiece(void* actor);

// Whether the watch the nail scope stands on has settled (live, or dead for good). Any thread.
bool NailWatchSettled();

// Settles the watch the nail scope stands on, until it is live: asked on the class set's moves, and on every tick while a
// piece waits on it. Per tick; a latched read after.
void Tick();

}  // namespace coop::building_join
