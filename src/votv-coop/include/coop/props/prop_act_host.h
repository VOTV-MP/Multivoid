// coop/props/prop_act_host.h -- the host's half of a client's take or use of a shared prop: a request is judged (the
// prop live, nobody else holding or reserving it, the reach, and last the act itself: the game's own conditions for
// the verb the request names, read on the host's copy), a grant reserves the prop for the sender, and the sender's
// commit makes the host destroy the prop itself and tell every other peer. Gameplay layer (principle 7). Game thread
// unless marked.
//
// The queue's Wait is the mid-join answer: a request before the sender's world is ready, before its body has a pose
// or while it holds a reservation stays at the head of its queue, and every one of those ends by the client's own
// event. The reservation has no timer on the host: the commit, the abort or the sender's departure ends it. A client
// that gives an ask up withdraws it with the abort's word, and one still queued leaves the queue.

#pragma once

#include "coop/element/intent_authority.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/props/prop_act_wait_cause.h"

#include <cstdint>
#include <optional>

namespace coop::net { class Session; }

namespace coop::prop_act_host {

void Install(coop::net::Session* session);
void Tick();                                      // serves every slot's queue; flushes the refusal tally
void OnDisconnect();                              // the session ended: tallies, refusals and reservations cleared
void OnPeerGone(uint8_t slot);                    // the DisconnectSlot fan-out; host only, self-gated
void OnRequest(const coop::net::PropActRequestPayload& p, uint8_t senderSlot);
// What the asker held when the request being judged arrived; inside the judge of a family with `notesHand`, else an empty hand.
const coop::hand_item::HoldSeen& HandAtArrival();
void OnCommit(const coop::net::PropActCommitPayload& p, uint8_t senderSlot);
void NoteBadSender();                             // the dispatcher saw a sender outside 1..kMaxPeers-1
void NoteShortPayload(uint8_t senderSlot);        // the dispatcher saw a payload of the wrong length
void RunSelftest();                               // the pure decisions, once per start; NOT the game thread

// The host's dev counters (TallyOf). The Fit* tallies name the term of an act's conditions that refused it; the reply
// to the sender stays WrongFamily (a family's budget answers QueueFull). MTA sends a reason byte per cause (CGame.cpp:3359) because its client rolls back a
// predicted entry; ours cancels at PRE and shows one line, so every refusal of the act is one reply reason. Withdrawn is no
// refusal: the client took its ask back.
enum class Tally : uint8_t { TargetGone, BadCommit, HeldAtDisconnect, DestroyFailed, QueueFullUnready, BadSender,
                             GrantUnsent, UnpackRollFailed, ConvertFailed, Withdrawn, FitUnread, FitBadFamily, FitTrash, FitNotProp, FitDenied, FitNoUseRow,
                             FitCollectRefused, FitPickupRefused, FitIgnoreSave, FitChild, FitPhysics, FitCanCollect,
                             FitCanHold, FitHeavy, FitMeshRoot, FitVolume, FitSaveClass, FitEquipRow, FitNotEdible,
                             FitFamilyArg, FitFamilyRule, FitFamilyHand, FitFamilyBudget, FitFamilyUnread, FitFamilyWait,
                             kCount };
// FitFamilyWait is no refusal and is never counted: a family's judge returns it for a verb on the held item whose key the host has
// not observed yet, and the request stays at its queue head (WaitCause::HeldKey) inside item_contents's bounded window. That head
// blocks the slot's later requests for up to the window's five seconds; at the bound the judge refuses as any other fit.
const char* TallyName(Tally t);   // "target_gone" ... "fit_family_wait"; "" past kCount

namespace internal {   // pure, no engine call: prop_act_selftest drives these (NOT the game thread)
enum class ActVerdict : uint8_t { Wait, Gone, WrongFamily, Held, Reach, Grant, Dead };
// Decide's inputs in the order Decide reads them. familyFits is read last: a request is refused for its act only
// once everything cheaper (the body, the prop, the hold, the reach) has passed. `askerDead` is the sender's life, for every verb;
// `classOk` is false for a target whose class is none of a state family's.
struct ActInputs {
    bool worldReady = false, holdsReservation = false, askerDead = false, hasBody = false, live = false, classOk = true,
         heldByOther = false;
    coop::element::IntentOutcome reach = coop::element::IntentOutcome::NoBody;
    bool familyFits = false;
    bool contentsOwed = false;   // a container whose contents have not gone to the asker: it would file them away empty
};
ActVerdict Decide(const ActInputs& in);

// The facts one act is judged on. `read` is false when a fact could not be read, and then nothing fits.
struct ActTraits {
    bool read, collectRefused, pickupRefused, ignoreSave, child, frozen, simulating, driven, canCollect, canHold,
         heavy, meshRoot, volumeFits, saveClass, equipRow, offered, foodBody, notEdible;
};
// The requester's own state (room, hunger) is no term of a fit: MTA's pickup reads the requester's health and armor on
// the server (CPickup.cpp:384-396), but a peer's inventory is not replicated here, so its replay refuses and aborts.
bool PocketFits(const ActTraits& t);   // putObjectInventory2 and addObject
bool HoldFits(const ActTraits& t);     // Hold Object and updateHold
bool UseFits(const ActTraits& t);      // the use verbs the lane carries
bool KnownFamily(uint8_t family);      // 1..3 and every family coop/props/prop_act_families registers with a verb (not Apply::None)
bool IsPropFamily(uint8_t family);     // 1..3: the verbs the prop census judges; a registered family judges itself
// The first term of the verb's fit that is false, in the order the fit reads them; none when the act fits.
std::optional<Tally> FirstRefusal(uint8_t family, const ActTraits& t);
std::optional<coop::net::PropActReplyPayload> ReplyFor(ActVerdict v, uint16_t id);
// A snack's commit never destroys by the lane: SnackEnded is its copy gone on the client (committed 1), SnackApplied the
// eater run with the copy alive there (committed 2); the host applies the reported delta to its own copy either way
// (coop/props/snack_act). `snack` is whether the grant was a USE of an actor that walks to prop_snack_C (a pocket or a
// hold of a snack is no snack commit); `flags` the commit's second byte. A registered family's commit never destroys: FamilyApply is its
// commit of 1 on a live target, taken by `familyApply` (the grant was a family whose result is written at the commit).
enum class CommitStep : uint8_t { BadCommit, Abort, TargetGone, Destroy, SnackEnded, SnackApplied, FamilyApply };
CommitStep DecideCommit(bool matched, uint8_t committed, bool liveAndSame, bool snack, uint8_t flags,
                        bool familyApply = false);
enum class AfterStep : uint8_t { DestroyFailed, FanOut };
AfterStep AfterDestroy(bool destroyed);
const char* VerdictName(ActVerdict v);   // "wait" "gone" "wrong-family" "held" "reach" "grant" "dead"
const char* CommitName(CommitStep s);    // "bad" "abort" "target-gone" "destroy" "snack-ended" "snack-applied" "family-apply"
}  // namespace internal

// The counters the drills judge by. A slot outside 1..kMaxPeers-1 reads 0.
uint32_t AnsweredFor(int slot, coop::net::PropActReason reason);   // replies sent per reason (Granted = grants)
uint32_t TallyOf(Tally t);
uint32_t WaitsOf(int slot, WaitCause c);                          // served Waits by cause (a counter, never a log)
uint32_t MaxDepthOf(int slot);                                    // the deepest the slot's queue has been this session
size_t QueuedOf(int slot);                                       // the asks waiting in the slot's queue now
uint32_t AnsweredTotal(int slot);                                 // the sum of AnsweredFor over every reason
uint32_t CommitsOf(int slot, internal::CommitStep s);             // commits taken per step
uint32_t UnpacksRolled();                                   // unpacks (an MRE's, a kit's) rolled on the host for a client
uint32_t ConversionsRun();                                  // conversions of kConverts' classes run for a client

namespace dev {   // called only from src/coop/dev/ (the act drills); compiled always, inert unless called
// Would the judge accept `family` on `actor`? FamilyFits' path with no tally bumped and no asker, so no client's row counts
// as driven. `*first` is the term that refuses, Tally::kCount when the act fits. Game thread.
bool CensusFits(void* actor, uint8_t family, Tally* first);
// Called from OnPeerGone with the leaver's slot and the eid it held, after its reservation is released; null by default. The
// departure's own event: the session-wide tally the same tick's DisconnectAll clears is not a place to read it from.
void SetOnHeldAtDeparture(void (*fn)(uint8_t slot, uint32_t eid));
// Called after a HostRun family's applyHostRun returned true (the verb ran on the host's copy for `slot`), with the request and the
// target, before the grant is answered; null by default. The host's own event of a verb it ran for a client.
void SetOnHostRun(void (*fn)(uint8_t slot, const coop::net::PropActRequestPayload& req, void* target));
}  // namespace dev

}  // namespace coop::prop_act_host
