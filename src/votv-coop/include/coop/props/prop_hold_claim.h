// coop/props/prop_hold_claim.h -- one hold per keyed prop or printed object: the host keeps the first hold it sees and refuses
// a second. Overview: docs/props.md.
//
// A grab is the game's own and runs on the grabbing machine before any message leaves it, so two players
// can take one prop inside one round trip. Two halves keep one holder. A peer whose copy another hold
// already drives lets its own player's grab go at the new-held edge, with the deny click and a line naming
// the holder. And the host judges every remote hold before its drive starts: a hold of a prop its own
// player holds, or that another client's hold drives, is refused to every client (PropHoldRefused). The
// refused holder lets go and sends no release, and every peer drops that hold's drive; a client that meets
// a second hold waits for the host's word instead of judging. Keyed Aprop_C props and printed objects only: a
// dragged swinger and a trash clump keep their own rules, and a hook's pull yields to a hand.
//
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WireKey;
struct PropHoldRefusedPayload;
}  // namespace coop::net

// MTA precedent: a passenger seat is first-wins -- an occupied seat is never taken, and a claimant with no
// free one is refused (FAIL_SEAT, CGame.cpp:3275-3340), which is this rule; the driver's seat is a jack,
// last-wins (CGame.cpp:3215-3260), and MTA's SYNCER is last-wins too (OverrideSyncer forces the new one over
// the old, CUnoccupiedVehicleSync.cpp:59-81), which this rule is not. Divergence: MTA judges before the
// client acts and confirms to everyone (CGame.cpp:3196) and fails the requester alone (CGame.cpp:3366);
// here the grab has already run on the grabbing machine, so the hold streams first and the refusal goes to
// every client.
namespace coop::prop_hold_claim {

// Cache the session. Game thread.
void Install(coop::net::Session* session);

// True for a prop whose holds the host arbitrates: a live keyed Aprop_C that is no swinger and no trash body, or a
// printed object.
bool IsArbitrated(void* actor);

// HOLDER, at the new-held edge of `actor`: false when another peer's hold drives this copy. The local grab is
// let go here, and the player hears the deny click and reads who holds it; the caller streams nothing for it.
bool AdmitLocalGrab(void* localPlayer, void* actor);

// RECEIVER, before hold `holdGen` of the peer in `slot` starts its drive on `actor`: true when it may start.
// HOST: a hold of a prop its own player holds, or that another slot's hold drives, is closed here and refused to
// every client. CLIENT: false while this peer's player or another slot holds the prop, until the host's refusal
// settles which hold stays.
bool AdmitRemoteHold(int slot, uint16_t holdGen, const coop::net::WireKey& key, void* actor);

// CLIENT: the host refused a hold. This peer's own lets the prop go and sends no release; another slot's closes
// and its drive ends. Validated at the router.
void OnRefused(const coop::net::PropHoldRefusedPayload& p);

// HOLDER: the host refused this peer's hold `holdGen`, so its release is not sent.
bool IsOwnHoldRefused(uint16_t holdGen);

// Peer slot `slot` left: the wait line said for its holds is forgotten, so the next occupant's holds say theirs.
void OnSlotLeft(int slot);

// [dev] How many times this session took a prop out of this player's hand: its own grab let go, and its hold refused.
uint32_t DrillLetGos();

// Session end: the cached session, the refusal records, the notice cooldown and the counters. Game thread.
void OnDisconnect();

}  // namespace coop::prop_hold_claim
