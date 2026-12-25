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

#include "coop/items/player_profile.h"
#include "coop/player/player_profile_store.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::player_inventory_sync {

// Cache the session pointer, register the profile's bulk type and the two save seams. Called at every session start.
void Install(coop::net::Session* session);

// ---- the live apply on join: host to client, then the save-object-ready hook ----

// HOST: send peer `peerSlot` its per-player profile (the one the store holds, else its file,
// FNV-verified with a .bak fallback, converted when an older build wrote it; the starter kit when there is neither --
// never another player's inventory), as one bulk stream to that ONE slot (coop/items/player_profile_stream). Called
// from the host tick while the slot is connected, its GUID has arrived and the push is owed, so the blob lands in the
// joiner's pre-world window. No-op off the host, when the peer's GUID hasn't arrived, or while the hosted world cannot
// yet convert an old profile. True when a stream was queued; a stream that does not end applied is owed again. Game
// thread.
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
// the KPP when none is found. coop/session/join_placement picks between them. Game thread.
enum class JoinPlacement : uint8_t { StartPoint, ProfilePose, AtHost };
JoinPlacement TakeJoinPlacement(float& x, float& y, float& z, float& yaw);

// Per-slot disconnect (host): re-arm the on-join push for that slot. The leaver's profile stays
// held by GUID. Client: no-op. Game thread.
void OnDisconnectForSlot(int peerSlot);

// Aggregate disconnect: the client clears its send-dedup and any pending apply. The host keeps
// what the store holds -- on a host this edge is the last client leaving. Game thread.
void OnDisconnect();

// CLIENT: send this client's profile now, on the stream's path, without asking whether it is due; a send restarts the
// stream's 30 s cadence. False when the stream is shut (not connected, or this world was not built from a host
// profile, so the host keeps the one it holds), when the items do not read, when a container holds more than the
// profile carries, or when no stream took it. True: `ended`, when given, runs once on the game thread when the newest
// profile stream ends, told whether the host applied it; a disconnect drops it. Game thread.
bool SendProfileNow(coop::net::Session* s, std::function<void(bool)> ended = {});

// CLIENT: whether this player's items are reported to the host: this world was built from a host profile and the items,
// as they stand, are not refused as past what a profile carries. Game thread.
bool ProfileReported();

// CLIENT: what the stream has done, for a drill that waits on it: the polls decided on and the streams queued since this
// process began, and whether the host has applied the items the last poll read. Game thread.
struct StreamState {
    uint32_t polls = 0;
    uint32_t sends = 0;
    bool current = false;
};
StreamState StreamReadout();

// HOST: how many client profiles have been handed to the store so far: one per stream that came from a sender with a
// GUID, an identical blob included (the store skips those, so its own state does not move). A reader waits on the count
// rising. Game thread.
uint32_t ProfilesReceived();

// HOST: a consumer of the client profiles the stream completed. Called on the game thread, once per received profile, right
// after the store's Put and its count above, with the sender's slot and GUID, what the store did with the blob, the
// profile as it was parsed and the received bytes (both valid only during the call; a subscriber copies what it keeps).
// The announce carries what is true at that point and no policy: Same, Quarantined and InvalidGuid are announced as they came.
// The list is called in registration order; a subscriber is added once at install
// and never removed, and a second Subscribe of the same function is a no-op. A subscriber only reads: it must not
// subscribe or unsubscribe inside a call, and must not call the profile store's mutators. False only for a null function.
using ProfileArrivedFn = void (*)(uint8_t slot, const std::string& guid, coop::player_profile_store::PutOutcome outcome,
                                  const coop::player_profile::Profile& profile, const std::vector<uint8_t>& blob);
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
