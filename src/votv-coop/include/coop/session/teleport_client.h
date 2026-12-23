// coop/session/teleport_client.h -- move a connected client, or the host, to a pose.
//
// A shipped moderation primitive, not a dev toy: /tp and /tphere (moderation.cpp) read the
// destination player's pose with PoseOfSlot and move the subject with MoveSlotTo, event_feed
// applies the wire packet on the receiving side, and the Players page's button for everyone broadcasts the host's
// pose to everyone. A JOIN does not use the wire verb -- a joiner places itself (net_pump, through
// ApplyLocally below), and a host teleport at world-ready overwrote that placement, since
// world-ready arrives after the client has already spawned.
//
// Direction: the wire packet is HOST -> CLIENT only; the host moves its own body through
// ApplyLocally. The senders self-gate on Session::Role::Host and no-op on a client. It mirrors
// MTA's `!tphere` chat command; the Players page's Teleport button submits that line.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
struct TeleportClientPayload;
}  // namespace coop::net

namespace coop::teleport_client {

// Cache the Session pointer so the action can snapshot host pose + broadcast.
// Called once from harness boot.
void SetSession(coop::net::Session* session);

// The Players page's button for everyone: HOST snapshots its own mainPlayer Location +
// Rotation and sends it to the clients (they K2_TeleportTo). HOST-only -- on a
// client this logs + no-ops. Safe to call off the game thread (the snapshot is
// posted to it).
void TeleportClientsToHost();

// The pose a teleport to `slot` lands on, into `out`: slot 0 is the host's own body, a slot from
// 1 the client's puppet (a puppet that lives and reads a position and a rotation). False, `out`
// untouched, when the slot is out of range or its body cannot be read, or the puppet has had no pose yet (it stands at
// its spawn placeholder). GAME THREAD. The
// puppet's rotation is its body yaw with no pitch.
bool PoseOfSlot(int slot, coop::net::TeleportClientPayload& out);

// What MoveSlotTo did. Moved: the move was made (slot 0) or the order was handed to the transport (a client).
// Gone: the slot no longer holds the player the caller named. Seated: the subject holds a seat, so nothing was done.
// Refused: not the host, the slot out of range, the pose refused, or the host's own move not made. SendFailed: the
// transport refused the order (not connected, channel closed).
enum class MoveResult : uint8_t { Moved, Gone, Seated, Refused, SendFailed };

// The /tp and /tphere move: put `slot` at the pose `p`. Slot 0 is the host's own body, moved now through
// ApplyLocally. A slot from 1 is a client: the order is sent at once through OrderToPose, after the slot's generation
// and the subject's seat are read again on this call, so a successor admitted into the seat is never moved and a seated
// player is never sent out of the ATV. GAME THREAD.
MoveResult MoveSlotTo(int slot, uint32_t generation, const coop::net::TeleportClientPayload& p);

// Sends the TeleportClient order that moves the peer at `slot` to `at`, facing `rot`, reliably and to that peer only.
// The one place a pose order is built: MoveSlotTo's send, and the callers that name a place of their own (the
// /cremate verb and its drill and probe). False when the send was refused (not connected, channel closed). The caller owns the
// seat's occupancy check. Game thread.
bool OrderToPose(coop::net::Session& session, int slot, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot);

// Receiver: apply the teleport on the local mainPlayer (K2_TeleportTo).
// Called from event_feed.cpp on incoming ReliableKind::TeleportClient AND
// gated to client-role receivers (host echo is a no-op). Game thread only.
struct ApplyArgs {
    float locX, locY, locZ;
    float rotPitch, rotYaw, rotRoll;
};
// Returns whether a teleport call REPORTED success (the primary teleportWObackrooms, or
// one of the two fallbacks). It is a report about the CALL, not about where the player
// ended up: the three-tier fallback means "something was dispatched", and VOTV constraints
// can still revert a K2_TeleportTo. A caller that needs to know the player actually MOVED
// must read the position back (coop::death_revive's revive conjunction does exactly that).
bool ApplyLocally(const ApplyArgs& args);

// Null when `args` is a pose a teleport can take: every component finite and the location within net::kMaxCoord.
// Otherwise a short reason, "non-finite" or "out of bounds". The one check the receive path and the host's own
// move both make before the engine call.
const char* PoseRefusal(const ApplyArgs& args);

// How many orders ApplyHostOrder has applied on this peer, from the process's start (it never resets): a drill's landing
// event on the peer that was moved. A reader takes its own base before it sends the command and compares with it, so
// an order that arrives ahead of the reply still counts. Game thread.
uint64_t HostOrdersApplied();

// True when `slot` occupies a seat in the host's own seat table (the ATV lane's, which also holds the witch car): the
// answer /tp and /tphere refuse on, asked again when the order is sent. Slot 0 is the host. Game thread.
bool SubjectSeated(int slot);

// The host's TeleportClient order, as event_feed receives it: ApplyLocally behind the /cremate drill's two default-off
// client knobs (an order that never applies; a player who dies as it does). Game thread.
bool ApplyHostOrder(const ApplyArgs& args);

}  // namespace coop::teleport_client
