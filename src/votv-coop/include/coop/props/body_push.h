// coop/props/body_push.h -- the player who bumps a resting prop syncs it, and only that player's own body moves it.
//
// A player's body that walks into a prop used to knock every copy, since its puppet stands in every world, and each copy
// settled the knock by its own physics: a woodchipper a client walked into came to rest up to 9 cm and 12 degrees from the
// host's. MTA's answer is that the player who bumps an unsynced element becomes its syncer (the client's push packet,
// CClientGame.cpp:4712-4733; the SERVER's judge and override, CUnoccupiedVehicleSync.cpp:476-509, not the client tree's file
// of that name): one physics source per push, and a remote ped is never a physics author. So a push is read from the local
// player's own body only, and a prop is syncd by the pusher's own peer.
// A CLIENT's push is a PropSyncClaim (reason BodyPush) the host judges like a throw's election; the claim-holder's copy
// streams while every other copy, the host's included, is driven. The HOST's own body makes the host coast a prop no row
// streams (prop_drive_host::Coast, cause BodyPush). Each peer keeps the props within a runner's second of its own player's
// body (a list refreshed once a second, nearest 64) and ten times a second compares their poses; a move over 3 cm or
// 3 degrees, more sideways than down, with the body within 1.5 m, is a push once prop_syncer or prop_drive_host judges the
// prop (a keyed one, in no hand, on no driven vehicle, with no row of its own). Game thread.
// One move down is taken too: a prop's that a row left awake against a player (MarkBeside).

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::props::body_push {

// The nearby list, the pose compare and the marks, from the driven-prop pump, on both roles.
void Tick(coop::net::Session& s, bool isHost);

// The row of element `eid` just ended on `actor` awake beside a player: a guest's synced row, or the host's coast. Its body
// wakes when the player's leaves it, and falls, which no push reads. So the next move of the prop is judged: a move down is
// taken as a push, once. The mark goes with that move, with the actor, when the body sleeps with no player beside it, and
// with the world and the session. A row moving the prop meanwhile is no move of it. Game thread.
void MarkBeside(uint32_t eid, void* actor);

// This peer's own write has just put `actor` in a new place (an End, a correction snap): the next read takes that pose as
// the anchor and reads no push from it. A prop not in the list is ignored. Game thread.
void Rebase(void* actor);

// A player stands within a push's reach of `actor` at `at`, and it is a prop this lane takes as pushed: the local player's
// body or a puppet's that has a pose, neither dead nor lying as a ragdoll. Both roles. Game thread.
bool PlayerBeside(void* actor, const ue_wrap::FVector& at);

// The session ended: the count is said, and the list and the marks forgotten.
void OnDisconnect();

}  // namespace coop::props::body_push
