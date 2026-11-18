// coop/building/building_join.h -- the join's explicit deletes for building pieces.
//
// A joiner's world is a photograph of the host's, cut at one instant while the host plays on. A piece the host loses
// between the cut and the joiner's ready edge stands in the joiner's world and not in the host's, and a list the host
// sends could not say so by leaving it out: a short or gated list reads the same as a destroyed piece. So the keys of
// the pieces the host's world held at the cut are kept per slot (CaptureJoinPieces), and at the slot's connect replay
// each one the host's world no longer holds is named gone, to that slot alone (SendJoinGone). It is the shape of
// hook_retrieve's join answer and join_window_baseline's removes, for the other family. Both key sets come from walks
// of the world, never from element rows: a piece the host never made a row for, or one whose row was released, must
// not read as gone, and a key counts as held when a live piece carries it now or carried it when the host made its row
// (a re-keyed piece is still the one the joiner's copy is). A walk that cannot answer sends nothing.
//
// On the joiner a `gone` destroys its copy of the piece, with the nail's drop suppressed: a nail's ReceiveDestroyed
// spawns its nailDrop, which would put a nail in the world that the host never made. The scope covers the whole destroy,
// so the nails a wall takes with it are covered too. Game thread.

#pragma once

namespace coop::building_join {

// HOST, the capture instant (save_transfer, beside hook_retrieve::CaptureJoinHooks): the keys of the pieces the world
// holds now, kept for `slot`. Only a live capture takes it; a join on the stale fallback keeps none and gets no gones.
void CaptureJoinPieces(int slot);

// HOST, the slot's connect replay, inside the snapshot scope and before the host enrols its rows: each captured key no
// live piece holds is sent gone to `slot`. Consumes the capture. A cut is stamped with the world it was taken in; one read
// after the world changed names nothing gone.
void SendJoinGone(int slot);

// A peer left, or the session ended: its kept keys go.
void OnPeerLeftSlot(int slot);
void OnSessionEnd();

// CLIENT: the host's `gone` for this copy. Destroys it with the nail drop suppressed. False when the destroy did not run.
bool DestroyPiece(void* actor);

// Settles the watch the nail scope stands on, until it is live. Per tick; a latched read after.
void Tick();

}  // namespace coop::building_join
