// coop/items/player_inventory_sync.h -- the per-player profile (coop/items/player_profile.h:
// what a player carries, wears and holds, their vitals, where they stood), host-persisted at <mod data dir>/coop_players/<host save>/<guid>.json. The GUID is derived from the
// key that peer PROVED at admission (coop/net/peer_identity.h), never from a value it sent.
//
// A joiner's world is built from a capture of the HOST's save object, and the carried items
// live in that object (saveSlot.GObjStack[0]), so without a substitution every joiner carries
// the host's items under the host's keys, and the host's status effects ride along as records
// of its world, which the join hook resets out of the joiner's copy. In session order: the host sends a joining peer its
// profile while that peer is still pre-world (a first join gets a starter kit under fresh
// keys), and the client writes it into the save object before the world materialises; the
// client streams its profile back as it changes (and at once after an admin's order, SendProfileNow),
// only from a world that was built from one;
// the host holds each complete, changed blob by GUID and cuts the held profiles to disk when its
// own world is saved, at no other moment (coop/player/player_profile_store.h says why). Nothing
// held and no file IS the first-join test.

#pragma once

#include "coop/player/player_profile_store.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; struct BlobChunkPayload; }

namespace coop::player_inventory_sync {

// Cache the session pointer and register the two save seams. Called at every session start.
void Install(coop::net::Session* session);

// ---- transport and host persistence ----

// Bidirectional PlayerInventoryBlob receiver (event_feed -> here); branches by role:
//   * HOST receiving from a CLIENT slot (1..): one chunk of that client's inventory STREAM.
//     Reassembles (per-sender) and hands a complete blob to the profile store, which holds
//     the newest one per GUID.
//   * CLIENT receiving from the HOST (slot 0): one chunk of the host's ON-JOIN apply blob.
//     Reassembles and, on completion, deserializes + stashes it as the pending
//     per-player inventory (HasPendingApply()), to be written into the save object by the
//     SaveObjectReadyHook before the world materializes.
// Game thread.
void OnReliable(const coop::net::BlobChunkPayload& p, uint8_t senderPeerSlot);

// ---- the live apply on join: host to client, then the save-object-ready hook ----

// HOST: send peer `peerSlot` its per-player profile (the one the store holds, else its file,
// FNV-verified with a .bak fallback; the starter kit when there is neither -- never another
// player's inventory). Chunked to that ONE slot over PlayerInventoryBlob. Called from the host tick the
// moment the slot is connected and its GUID has arrived, so the blob lands in the joiner's
// pre-world window. No-op off the host or when the peer's GUID hasn't arrived. Returns true iff
// the blob was actually enqueued -- the caller (HostPersistTick) latches "sent" ONLY on true, and retries next tick on a channel-busy refusal
// (else the connect-edge refusal was never retried -> the client never got its inventory). Game thread.
bool SendInventoryToSlot(int peerSlot);

// CLIENT: true once the host's on-join apply blob has arrived + deserialized (the join boot waits
// on this before loading the world, so the SaveObjectReadyHook always has the data). Game thread.
bool HasPendingApply();

// CLIENT: the next save object to come ready belongs to a join, so the hook may substitute the
// profile into it (or empty the host's items out of it when none arrived), and the hook resets the
// host's status effects out of it before either. One-shot, consumed by
// the hook and cleared on disconnect; the join boot calls it right before each world load. Every
// other load in the process -- a later Host-with-save above all -- is left alone. Any thread.
void BeginJoinApply();

// CLIENT: where the join's world appearance puts this player, taken once: a later body in the same
// session is a respawn, which belongs at the start point. ProfilePose fills x, y, z and yaw with where
// the applied profile says the player stood. AtHost (the dev row join_at_host) leaves the player where
// the transferred save put it, the host's own position. StartPoint on a first join, for a player who
// left dead, with no profile applied, and for every later body: the KPP gate while the world is a
// fresh game (day 0 to 2), after that the floor beside the base's bed (coop/player/shelter_spot),
// the KPP when none is found. net_pump picks between them. Game thread.
enum class JoinPlacement : uint8_t { StartPoint, ProfilePose, AtHost };
JoinPlacement TakeJoinPlacement(float& x, float& y, float& z, float& yaw);

// Per-slot disconnect (host): re-arm the on-join push for that slot. The leaver's profile stays
// held by GUID. Client: no-op. Game thread.
void OnDisconnectForSlot(int peerSlot);

// Aggregate disconnect: the client clears its send-dedup and any pending apply. The host keeps
// what the store holds -- on a host this edge is the last client leaving. Game thread.
void OnDisconnect();

// CLIENT: send this client's profile now, on the stream's path, past the stream's hash and cadence
// checks; a send restarts the stream's 30 s cadence. False when the stream is shut (not connected,
// or this world was not built from a host profile, so the host keeps the one it holds), when the
// items do not read, or when the transport refused or the profile is too large. Game thread.
bool SendProfileNow(coop::net::Session* s);

// HOST: how many client profile blobs have been assembled and handed to the store so far: one per complete stream
// that came from a sender with a GUID (a complete stream dropped for want of one is not counted), an identical blob
// included (the store skips those, so its own state does not move). A reader waits on the count rising. Game thread.
uint32_t ProfilesReceived();

// HOST: a consumer of the client profiles the stream completed. Called on the game thread, once per received profile, right
// after the store's Put and its count above, with the sender's slot and GUID, what the store did with the blob, and the
// received bytes (`blob` is valid only during the call; a subscriber copies what it keeps and parses it itself). The
// announce carries what is true at that point and no policy: Same, Quarantined and InvalidGuid are announced as they came.
// The table is fixed (kMaxProfileSubscribers) and called in registration order; a subscriber is added once at install
// and never removed, and a second Subscribe of the same function is a no-op. A subscriber only reads: it must not
// subscribe or unsubscribe inside a call, and must not call the profile store's mutators. False when the table is full.
using ProfileArrivedFn = void (*)(uint8_t slot, const std::string& guid, coop::player_profile_store::PutOutcome outcome,
                                  const std::vector<uint8_t>& blob);
constexpr size_t kMaxProfileSubscribers = 4;
bool SubscribeProfileArrived(ProfileArrivedFn fn);

// HOST: how many writes of the hosted world's save object have been seen and had their profiles cut to disk (the
// last step of the save seam; a write the seam refuses is not counted). A reader waits on the count rising. Game thread.
uint32_t WorldSavesWritten();

// Per-tick: the client's outbound inventory stream, or the host's on-join push, by role. It
// also carries a one-shot read-verify self-test (ini inventory_selftest=1) that reads the local
// saveSlot inventory a few seconds after world-up and logs what it found; that part is a no-op
// unless the flag is set. Game thread.
void Tick();

}  // namespace coop::player_inventory_sync
