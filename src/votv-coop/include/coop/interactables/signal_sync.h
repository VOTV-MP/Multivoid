// coop/interactables/signal_sync.h -- the desk SIGNAL-LIBRARY mirror (gamemode.savedSignals_0):
// appends and deletes, in the email_sync shadow shape (coop/world/email_sync.h carries the
// invariant discussion; a deliberate second instance, to be extracted on a third). Game thread.
//
// Every peer shadows the array with a per-row POD instance key (raw bytes, no reflected call at
// cadence; saved_signals::RowKey), and a row's cross-peer identity is signal_wire::ContentHash over
// its serialized, image-free blob. A 1 Hz positional diff runs under the append-at-tail invariant
// -- saveSignal and copySignal append, deleteSignal removes. An APPEND broadcasts the serialized
// row (SavedSignalAppend, host-relayed) and receivers replay the native gamemode.saveSignal, which
// rebuilds the pane, the specials and the forceObjects bookkeeping. A SHRINK broadcasts the removed
// hashes (SavedSignalDelete) and receivers resolve their own index by hash, then call deleteSignal;
// that covers the plain delete and the list side of the export-to-drive MOVE, while the drive's
// CONTENT is a known gap. A wire apply registers a key-to-hash mark the next poll adopts as sent,
// so it never echoes. What the lane cannot take yet waits in its pen (coop/row_pen), as does a delete
// ahead of its append. World-down drops the shadow; it re-primes silently at world-up.

#pragma once

#include "coop/net/protocol.h"
#include "coop/session/disconnect_edge.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::signal_sync {

void Install(coop::net::Session* session);

// --- The ready-edge join seed: state authored during a joiner's 30-60 s load window would
// otherwise never be delivered, the joiner being past the save transfer and not yet replaying.
// savedSignals_comp_0, the save mirror of the live array, rides the save transfer; rows authored
// after that snapshot ride this seed instead, through the shared coop/session/join_seed helper.
// HOST, game thread. Capture at save_transfer's OnRequest scratch-serialize; seed (both signs, as a
// multiset) at subsystems::ConnectReplayForSlot, or once the list can be read again; cancel at the
// transfer-teardown site. Per-slot; consume-once.
void CaptureJoinSnapshot(int peerSlot);
void CancelJoinSnapshot(int peerSlot);
void QueueConnectBroadcastForSlot(int peerSlot);
// HOST: `peerSlot`'s snapshot is taken and its seed still to come, so a row appended now rides the seed.
bool JoinSnapshotCaptured(int peerSlot);
// Whether the lane has settled against its saved-signal array: rows that arrive now are tried at once,
// not parked for the settle. Game thread.
bool Settled();

// The lines from other peers, rows and deletes, that wait in this lane's pen. Game thread.
size_t WaitingRows();
// The deletes this lane's pen holds for a row that has not come. Game thread.
size_t HeldDeletes();
// The lines that ever waited in this lane's pen, over the process. Game thread.
uint64_t RowsEverWaited();
// The rows this process's poll has broadcast as new, over all its sessions. Game thread.
uint64_t AppendsSent();
// The polls that left no row of the list unsent, over the process: once it rises, what the list held is on the wire.
// Game thread.
uint64_t PollsSent();
// The pen's lines this process has sent to joiners, rows and deletes, over all its sessions. Game thread.
size_t LinesForwarded();
// Whether a joiner's seed waits for the list. Game thread.
bool SeedOwedToAny();
// The rows the list held that the shadow had not met when the last flush ran, and the rows gone from it that the
// shadow still held; 0 for a flush that found the list away. Game thread.
int32_t RowsMetInFlush();
int32_t RemovalsMetInFlush();

// The hash that names the row standing at `index` on every peer: the one it was sent under, which the game's own copy of the row
// may not hash to on this one; its own content's when it was not received. 0 when there is no such row. Game thread.
uint64_t RowIdentity(int32_t index);

// Called after each row from another peer the game took, in the same call; one listener, the deck's play that waits for its
// row (coop/interactables/deck_play_sync). Game thread.
void SetRowAppliedListener(void (*fn)());

// Slot teardown (roster row transition): drop the leaver's half-assemblies +
// seed bracket so a recycled occupant can never inherit them.
void OnDisconnectSlot(int peerSlot);

// Per-tick: the pen's drain, a few lines a tick, throttled resolve, the 1 Hz shadow poll and the held
// deletes' retry.
//
// A user RENAME (the slot widget's edit box) reallocates the row's name FString, so its instance
// key changes and the diff re-broadcasts the row as a delete plus an append. Renames converge; the
// row moves to the tail on the mirrors, which is cosmetic.
void Tick();

// HOST, at a joiner's first world-ready, before its slot is marked ready: one poll now, so the peers ready then
// are told what the list holds and the joiner gets it by its seed. Nothing while the list is away or unread.
// Returns the list's row count, -1 when it did not poll. Game thread.
int32_t Flush();

// Wire ingest: one chunk of an appended row, the laptop photo with it (signal_wire says when it
// cannot ride).
void OnAppendChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot);

// Wire ingest: one content-keyed delete.
void OnDelete(const coop::net::ContentHashPayload& p, uint8_t senderSlot);

// Aggregate teardown. Everything goes at either edge but the pen: a host whose last guest left keeps what
// waits there.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::signal_sync
