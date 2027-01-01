// coop/creatures/erie_carry.h -- a guest carries the living Erie: the host's own, in the guest's puppet's hand.
//
// Picking the Erie up (eriePlushLive_C's actionOptionIndex 7) turns it into its drag, a physics thing in the player's hand,
// and the drag turns back into an Erie where it lands. For a guest the host runs that pick-up on the guest's puppet, so
// the drag is the host's, born, gripped and landed by the game's own bodies, and its poses reach everyone, the carrier too,
// on the world-actor lane. The guest asks for the pick-up (coop/props/prop_act_erie) and for the let-go or the throw
// (ThrowIntent, the clump's own message, told apart by the element id). ErieCarry tells the carrier alone which drag it
// holds, and that the hold ended, whoever ended it. Until that word its use and fire presses stay the carry's.
// A hold ends when the carrier lets go or throws, falls, dies or leaves, when the host's own hand takes the drag, when the
// puppet's hand no longer grips it, and when the drag is gone: it landed (against a floor or a wall it was pushed into, as
// in a game alone), or the host collected it. The carrier knows of every hold that stands: one it cannot be told of is not
// kept, and the word of an end is sent until it goes. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; struct ErieCarryPayload; }
namespace ue_wrap { struct FVector; }

namespace coop::erie_carry {

// ---- the host ----

// Why slot `slot` cannot take an Erie up now, or null: no puppet that stands, something in the puppet's hand, or the end
// of its last hold still to be told.
const char* Refusal(uint8_t slot);

// Whether `slot` carries an Erie's drag.
bool Carries(uint8_t slot);

// Runs `erie`'s own pick-up on `slot`'s puppet. True when the body ran, which ends the Erie; the hold then stands unless
// the grip did not take or the carrier could not be told, and the drag falls and lands where it was born.
bool TakeUp(coop::net::Session& s, uint8_t slot, void* erie);

// A guest's ThrowIntent. True when `eid` is the drag `slot` carries, which is let go and, for a hard throw, thrown.
bool OnThrowIntent(uint8_t slot, uint32_t eid, uint8_t mode, const ue_wrap::FVector& camFwd);

// HOST, per frame: each hold's target from the puppet's view, the ends no message brings, and the word of an end that did
// not go out. Nothing with no hold and no such word.
void Tick(coop::net::Session& s);

void OnPeerLeft(uint8_t slot);

// ---- the guest ----

// The drag this player carries, 0 for none.
uint32_t CarriedEid();

// The host's word on this player's hold.
void OnCarry(const coop::net::ErieCarryPayload& p);

// The use key's press, and the fire key's with the camera's forward (coop/props/trash_use_intercept). True when the press was
// the carry's, its ask sent already or not: the native one is cancelled, so it opens no use menu and uses nothing in the hand.
bool OnUsePress(coop::net::Session& s);
bool OnFirePress(coop::net::Session& s, const ue_wrap::FVector& camFwd);

void OnDisconnect();

namespace dev {   // called only from src/coop/dev/ (the Erie drill); counted always
struct Counts {
    uint32_t taken = 0;      // HOST: holds begun
    uint32_t dropped = 0;    // HOST: let go by the carrier's word
    uint32_t thrown = 0;     // HOST: thrown by it
    uint32_t holderGone = 0; // HOST: let go because the carrier fell, died or left
    uint32_t gone = 0;       // HOST: ended with the drag, still in the hand
};
const Counts& Read();

// HOST: the holds a leave ended, and the last one's drag. Kept past the session's end, which the last guest's leave
// brings in the same pass and which resets Counts.
struct LeaveEnds { uint32_t count = 0; uint32_t eid = 0; };
const LeaveEnds& ReadLeaveEnds();
uint32_t HeldEid(uint8_t slot);   // HOST: the drag `slot` carries, 0 for none
}  // namespace dev

}  // namespace coop::erie_carry
