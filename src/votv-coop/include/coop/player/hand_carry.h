// coop/player/hand_carry.h -- a client's held item, carried to the host for the span of one verb the host runs for it.
//
// A game verb that reads the requester's hand (the Omega's get_reports reading a floppy disc, a hole's playerUsedOn
// reading what the player holds) reads the HOST's puppet of that client, but the item is on the client's machine. So the
// item travels: the press captures the held actor's save record into the command (CLIENT), and the host builds a real
// copy of it for the verb's span, in the puppet's hand (HOST). The copy never leaves the host: it is marked so neither
// its birth nor its destroy is published. When the verb destroys it, the host answers that it consumed the held item,
// and the client's own machine destroys the actor through the game's destroy, if it is still the one it pledged.
// Nothing imitates the verb's effect. Which classes a lane carries is the lane's rule, given to the capture's caller
// and to the tail judge; this module knows no class.
//
// Principle 7: gameplay/network module; engine access through ue_wrap only. Game thread. Page: docs/npcs-and-kerfur.md.

#pragma once

#include "coop/player/hand_item.h"  // kHandBudget

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdint>
#include <optional>
#include <string>

namespace coop::hand_carry {

// The grace the hand lane's history is asked with by every host judge of a client's held item (the disc's tail, a dig's tool): one
// refill of the lane's own budget (hand_item::kHandBudget), the longest the newest hand state waits for its token. A hold that ended up
// to this long before the request arrived still counts. A take the lane has not applied yet is not in the history at all.
inline constexpr uint64_t kHandLagMs = static_cast<uint64_t>(1000.0f / coop::hand_item::kHandBudget.perSecond);

// ---- CLIENT ---------------------------------------------------------------------------------------------------

// What a client's press pledged: the actor in its hand, by slot and serial, so the host's word later destroys that
// actor and no other. The class and the name are for the log. The pledge makes the HONEST race safe (a player who swaps
// or stows the item inside the round trip keeps what it holds); it is no guard against a forged record, which can already
// keep an item and have its data taken.
struct Pledge {
    ue_wrap::CachedObjRef actor;
    std::wstring cls;
    std::wstring name;
};

// What a press carries: the held actor's record as the game itself serializes it, and the pledge.
struct Capture {
    ue_wrap::save_record::SaveRecord record;
    Pledge pledge;
};

// The actor in the local player's hand, nothing when the hand is empty or unreadable.
void* LocalHeld();

// At the seat (a script-gate PRE on the game thread, where an engine call is allowed): `held`'s record captured, with its
// pledge. The caller has already judged the class by its lane's rule. Nothing when the capture failed or the record is
// past the wire's bounds; the module logs nothing, the caller says it in its own words.
std::optional<Capture> CaptureHeld(void* held);

// The host consumed the actor this pledge names: destroyed through the game's own destroy when the hand still holds
// that actor and no other, else a miss (the player swapped or stowed it within the round trip), said either way. True
// when the actor was destroyed here.
bool OnConsumed(const Pledge& pledge);

// ---- HOST -----------------------------------------------------------------------------------------------------

// What the host makes of a tail at its arrival. Malformed: a hostile client's word (a name past its bound, a class the
// lane refuses), dropped and counted, unanswered. Unavailable: an honest client the host cannot serve yet (the class is
// not loaded here, or the hand lane has not shown the item), answered when the command is served.
enum class TailVerdict : uint8_t { Ok, Malformed, Unavailable };

// A lane's rule for the class a tail names, run once the class has resolved and before the hand lane is asked: the
// verdict Ok lets the tail on, Malformed or Unavailable ends the judgement with that verdict, and `why` names the cause.
// The lane's leaf checks of the record belong here too, so its verdicts keep their order.
using AllowFn = TailVerdict (*)(void* cls, const ue_wrap::save_record::SaveRecord& tail, const char** why);

// The tail's name must be within the wire's bound, its class must resolve here (an unloaded class is Unavailable, an empty
// one Malformed), `allow` must pass it, and its class must EQUAL the class `slot`'s hand lane announced, judged by
// hand_history at the command's arrival `arrivalMs` with the lane's own pace as its grace. `why` names a Malformed or an
// Unavailable.
TailVerdict JudgeTail(const ue_wrap::save_record::SaveRecord& tail, uint8_t slot, uint64_t arrivalMs, AllowFn allow,
                      const char** why);

// The span of one verb on a client's held item: a copy of the record is built at `slot`'s puppet, in the puppet's hand,
// and the puppet's own hand is put back on every exit, with the copy destroyed if it is still alive. The copy is never
// published (not its birth, not its destroy), its collision is off from its deferred begin and its physics from its finish, and it lives no longer than the verb's
// synchronous call. The span counts the PropSpawn and PropDestroy messages the session accepted from its construction to
// Close, which nothing unrelated can fit into: the evidence that the copy was not published.
class HandScope {
public:
    HandScope(uint8_t slot, const ue_wrap::save_record::SaveRecord& record);
    ~HandScope();   // Close
    HandScope(const HandScope&) = delete;
    HandScope& operator=(const HandScope&) = delete;

    // Whether the copy stands in the puppet's hand: false when it could not be built, and the verb is then not run.
    bool ok() const { return ok_; }
    // After the verb: whether the copy is gone, which the verb's own destroy does. (The caller also asks the verb's own
    // owner whether it holds the item: a copy that something else removed is no consumed item.)
    bool Consumed() const;
    // The puppet's hand is its own again and a living copy is destroyed; the span's count is final. Idempotent.
    void Close();
    // PropSpawn plus PropDestroy messages the session accepted over the span (after Close).
    uint32_t Published() const { return published_; }

private:
    void* puppet_ = nullptr;
    void* previous_ = nullptr;  // the puppet's holding_actor before the write
    bool wrote_ = false;
    bool ok_ = false;
    bool closed_ = false;
    uint8_t slot_ = 0;
    uint32_t sentBefore_ = 0;
    uint32_t published_ = 0;
    ue_wrap::CachedObjRef copy_;
};

// Instruments (the kerfur serve drill, leg D), this process: the spans that built a copy, and the PropSpawn and
// PropDestroy messages the session accepted inside all of them.
uint32_t Carries();
uint32_t PublishedInCarries();

}  // namespace coop::hand_carry
