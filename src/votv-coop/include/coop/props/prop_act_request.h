// coop/props/prop_act_request.h -- the client's half of a take or use of a shared prop: a watch on each verb cancels
// a client's call on a shared prop and asks the host (a food, soap, MRE or pills row asks only for a call the client's copy
// predicts will destroy the prop; a batteries row asks for every action 4, and a press that ends in the game's hint aborts at
// the replay; a snack row asks for every eat, sip or open: coop/props/snack_act), the host's reply is taken (a refusal shows
// a line unless the host's hint came ahead of it, a grant replays the verb under a latch and sends the commit) and the destroy
// seam is told which destroy is the replay's. The same watches cancel the host's own take or use of a prop a client has
// reserved. Gameplay layer (principle 7). Game thread.
//
// One act is pending at a time (a HostRun family keeps its asks in a table instead, below). An honest wait ends in milliseconds, since every host Wait ends on the client's own
// event; the 10 s bound covers a transport that refused the reply. Every request whose wait ran out is kept until the
// host answers it, and a grant that comes after the bound is answered with an abort, so the host's reservation never
// outlives the client's wait.

#pragma once

#include "coop/net/host_arrivals.h"
#include "coop/net/protocol.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"   // FName
#include "ue_wrap/core/script_gate.h"  // Verdict
#include "ue_wrap/core/types.h"        // FVector

#include <cstddef>
#include <cstdint>
#include <optional>

namespace coop::net { class Session; }

namespace coop::prop_act_request {

void Install(coop::net::Session* session);      // registers the watches on a take or use and the registered families', on either role
void Tick();                                     // settles the watches; sends the commits the transport refused again;
                                                 // the 10 s expiry of an open record; a parked replay (dev)
void OnDisconnect();                             // the pending record, the next id, the unsent commits, the latch, the
                                                 // expired requests, the last stale reply and the counters cleared
void OnReply(const coop::net::PropActReplyPayload& p);

// The destroy seam asks, before its keyed-interactable gate: is `actor` the target of the replay running now? Sets the
// latch's destroyed flag on a match.
bool NoteSeamDestroy(void* actor);

namespace internal {   // pure: prop_act_selftest drives it
enum class ReplyAction : uint8_t { Stale, Refused, BadReason, Granted };
ReplyAction DecideReply(bool pending, uint16_t pendingId, const coop::net::PropActReplyPayload& p);
const char* ReplyActionName(ReplyAction a);   // "stale" "refused" "bad-reason" "granted"

// What the registered families' watches (coop/props/prop_act_families) take from the table's own: the session while a host link is
// up, whether a call is the replay running now, and the host's own call cancelled for another slot's reservation.
coop::net::Session* LinkedSession();
bool ReplayingTarget(void* target);
bool ReplayInProgress();   // a granted verb is being replayed now (the latch holds a target): a family PRE on another target cancels
ue_wrap::script_gate::Verdict HostPre(void* target);
}  // namespace internal

// The row of the verb a record replays. kUnpack is an open whose contents the host rolls: an MRE, a first aid kit.
// kFamily is a family registered in coop/props/prop_act_families (the Omega's put-on and take-off): its replay or its
// apply at the grant is the family's own, found by the record's `family` byte.
// kConvert is a use the host runs on its own copy and whose births reach every peer (prop_act_host's kConverts): a cooking
// food's own action 4 that turns it into another, a cookie tray's and a bread mold bread's (each into what it holds), the
// Arirals' bomb box's action 4 (its blast), and the lantern prank's notepad, whatever the action.
enum Row : uint8_t { kPocket = 1, kHold, kFood, kUnpack, kPills, kSoap, kSnack, kFamily, kConvert };

// The convertible classes, in the order of prop_act_host's kConverts and of the watch rows built from them: the four foods,
// the bomb box, the cookie tray, the bread mold bread, then the notepad, last. prop_act_host static_asserts its table
// against the count.
inline constexpr size_t kConvertCount = 8;
inline constexpr size_t kBusterNoteIndex = kConvertCount - 1;

// The pending record: the target's element id and the call's arguments, as the replay needs them.
struct Pending {
    bool open = false;
    uint16_t id = 0;
    uint32_t eid = 0;
    uint8_t row = 0;                               // a Row
    ue_wrap::CachedObjRef target;
    uint64_t sentMs = 0;
    coop::net::HostArrivals atSend;                // what the host's messages counted as the ask was sent
    bool noNotify = false;                         // kPocket
    ue_wrap::CachedObjRef hitComponent;            // the use rows and kSoap
    ue_wrap::FVector hitLocation{};
    uint8_t action = 0;
    ue_wrap::CachedObjRef lookAt;                  // the four action rows and kSoap
    ue_wrap::reflection::FName holdPropName{};     // kSoap
    uint8_t family = 0;                            // kFamily: the registered family's wire byte
    char verb[coop::net::kPropActVerbBytes] = {};  // kFamily: the family's argument (the wire's verb field)
    bool replayHeld = false;                       // dev: HoldReplayUntilGone parked the replay of a grant
};

// Opens the record and sends the request (the watches call it). False when a record is open already, a double press
// that shows nothing, or when the send failed: the record then stays closed and the line "The host could not be asked;
// try again." shows. Ids skip 0. Game thread.
bool Ask(const Pending& filled, coop::net::PropActFamily family);

// A wanted-state family (Family::wanted) has one pending ask for each target instead of one for the client: Ask sends it under a
// new id, and one still pending for the same target is superseded (its reply is counted and ignored, and nothing is committed: a
// HostRun verb reserved nothing). At most kMaxWanted asks are pending; one past it drops the oldest, said once. The newest
// pending ask of `family` on `eid`, or null: the base of the next press, which asks for the state past the one pending.
inline constexpr size_t kMaxWanted = 8;
// A HostRun family that is no wanted state (a churn's crank) keeps its asks in the same table with none superseding another: each press is a
// request and a reply of its own, up to the family's queueDepth in flight for one target (the lane's 2 when it names none) and kMaxWanted in
// all; a press past either is cancelled, said once. An AtCommit ask stays one for the client, its reservation being single.
const Pending* NewestWanted(uint8_t family, uint32_t eid);
// Whether an ask of `family` is in flight here, on any target: a family that keeps one ask at a time cancels a press past it.
bool InFlight(uint8_t family);

namespace dev {   // called only from src/coop/dev/ (the act drills); compiled always, inert unless called
struct LastReply { uint16_t id = 0; uint8_t granted = 0, reason = 0; uint32_t count = 0; };
LastReply LastStaleReply();          // the last reply that matched no record (a forged request's answer), and how many
void DestroyInsideNextReplay(void* actor);   // held as a CachedObjRef; destroyed after the verb, inside the latch
uint16_t PendingId();                // the open record's id, 0 when none (ids skip 0)
// While set, a Pocket or Hold is sent for `eid` alone: Ask returns false for any other with nothing sent (the verb stays
// cancelled), and 0, which names no element, sends none. std::nullopt is as shipped.
void OnlyAsk(std::optional<uint32_t> eid);
void HoldCommits(bool on);           // while on, a commit is queued in send order instead of sent; ReleaseHeldCommits
                                     // sends the queue and the hold stays on until HoldCommits(false)
void ReleaseHeldCommits();
void HoldReplayUntilGone(bool on);   // a grant parks the replay; Tick aborts it once the target's mirror is gone
void SetBeforeVerb(void (*fn)(void* target));   // called with the target right before the replay's verb runs; null by default
uint32_t RefusedCount(coop::net::PropActReason reason);   // replies this client took as refused, per reason
uint32_t HostCancels();              // the host's own takes and uses cancelled for a client's reservation
uint32_t LateGrantsAborted();        // grants for an expired request, answered with an abort
size_t ExpiredPending();             // requests whose wait ran out, or a wanted-state ask superseded, and whose reply has not come in
bool NotReadyShown();                // the "Not ready yet" line has shown this session (its first show is never limited)
}  // namespace dev

}  // namespace coop::prop_act_request
