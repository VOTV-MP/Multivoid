// coop/props/child_prop_break.h -- a level building's own prop (a bunkhouse door) breaks on every machine.
//
// A child-actor prop is built by its parent's ChildActorComponent on every machine, so it has no element and no shared key,
// and the destroy seam sends nothing for it. Its break is the host's: a client's damage on a prop it does not author is
// cancelled (coop/props/prop_damage_gate). The host's break makes the loose door, a birth every peer gets, and then
// destroys the hung one, which every client kept. The host now watches `broken`, and comp_physicsImpact's fireDamage (it
// runs `broken_fire` and destroys its owner), and names the prop by class and portable key (coop/element/portable_identity,
// the same on every machine) in ChildPropBreak; a client destroys its copy.
//
// A client's swing at one cannot go as a HitIntent, which carries an element id. It goes as ChildPropHitAsk: queued per
// sender with the eye and aim its puppet held at arrival, judged by coop/player/hit_judge on the swing's own line (OnPiece:
// the prop is the first thing that line meets, near the point), and run through the prop's own addDamage. A swing alone asks:
// a client's shot at one is lost. A joiner builds the door again from the level, so at its world-ready it is sent every one
// broken since the host's world loaded. The list goes with the world, not with the last client. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct ChildPropBreakPayload;
struct ChildPropHitAskPayload;
}  // namespace coop::net

namespace ue_wrap { struct FVector; }

namespace coop::child_prop_break {

// Caches the session and takes the two watches (once per process). Called each time the install fanout runs.
void Install(coop::net::Session* session);

// HOST: serves each sender's queue head and closes the refusals' window.
void Tick();

// CLIENT: this machine's own swing landed on `prop`, which no element names (coop/props/hit_target_prop). True when the
// host was asked; the caller cancels the local call either way.
bool AskHit(void* prop, float damage, const ue_wrap::FVector& hitLoc);

// HOST: a client's swing at a child prop. The size, the slot and the numbers were checked at the receive edge.
void OnHitAsk(int senderSlot, const coop::net::ChildPropHitAskPayload& p);

// CLIENT: the host broke a child prop.
void OnBreak(const coop::net::ChildPropBreakPayload& p);

// HOST: a client's world is ready: it is sent every child prop broken in this world.
void OnPeerWorldReady(uint8_t slot);

// The refusals' tally. The broken list stays: a host whose last client left owes the next one the same doors.
void OnDisconnect();

// [dev] HOST: the swings refused, and applied, since the process began.
uint32_t DevRefused();
uint32_t DevApplied();

// [dev] HOST: why the newest swing was refused, the judge's or this lane's static string; empty before the first.
const char* DevLastRefusal();

// [dev] HOST: empties the broken list, as a lane that dropped it at the last leave would: the drill's red of its alone arm.
void DevForget();

}  // namespace coop::child_prop_break
