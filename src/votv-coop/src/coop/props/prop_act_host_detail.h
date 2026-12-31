// coop/props/prop_act_host_detail.h -- what the host's half of prop_act shares between its files: the request queue, the judge
// and the serve loop (prop_act_host.cpp), the log of a waiting head (prop_act_host_wait.cpp) and the arrival of a client's commit
// (prop_act_commit.cpp). Co-located private header of coop/props/prop_act_host: not an API. Game thread.

#pragma once

#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_wait_cause.h"

#include <cstdint>

namespace coop::prop_act_host::detail {

struct Queued {
    coop::net::PropActRequestPayload req;
    coop::hand_item::HoldSeen hand;   // the asker's hand as the request arrived, for a family with `notesHand`
    uint64_t arrivedMs = 0;           // coop::net::NowMs as the request arrived
};

constexpr int kWaitCauses = static_cast<int>(WaitCause::kCount);
constexpr int kCommitSteps = 7;

// The pace heads are taken off a slot's queue at: one bucket for the prop verbs and every family that names no pace, and one for each
// family that does (Family::serveBudget). A player taking props one after another clicks several items a second, and
// the old 4 at once and 2 a second slowed every act past the first second to one per 500 ms (Ghezra/Multivoid issue 45); the queue's
// cap, one held act per player and this bucket bound what a sender costs.
constexpr coop::net::IntentBudget kBudget{16.0f, 8.0f};

struct Slot {
    coop::net::IntentQueue<Queued> queue;
    uint32_t answered[coop::net::kPropActReasons] = {};
    uint32_t waits[kWaitCauses] = {};
    uint32_t commits[kCommitSteps] = {};
    uint32_t maxDepth = 0;
    coop::net::IntentBucket serve[coop::prop_act_families::kMaxFamilies + 1];   // by the family's place in the table; the last is the shared one
    uint8_t grantedFamily = 0;  // the verb the slot's reservation was granted for; 0 while it holds none
    bool hostRunWaiting = false;   // the head waits for the feedback seams (a HostRun family); the stamp is its own
    uint64_t hostRunSinceMs = 0;
    bool hostRunSaid = false;      // the bound's refusal, said once for the slot
    uint64_t headSinceMs = 0;      // when the present head first waited; 0 while it has not
    WaitCause headCause = WaitCause::NotReady;   // what it waited for last
    uint32_t waitSaid = 0;         // a bit per cause a slow head has been named for
    bool askedAny = false;         // the occupant has sent an ask, and `newestAsk` is the last one's id
    uint16_t newestAsk = 0;
};

// ---- prop_act_host.cpp ----
extern coop::net::Session* g_session;
extern coop::roster_ledger::PerSlotState<Slot> g_slots;
extern uint32_t g_tally[static_cast<int>(Tally::kCount)];
extern coop::net::RefusalTally g_refusals;
extern bool g_rollingUnpack;        // an unpack's roll is running: the achievement watch refuses what it makes
extern uint32_t g_unpacksRolled;
extern uint32_t g_conversionsRun;

bool InRoster(int slot);
bool IsHost();
coop::net::RefusalTally::Clock::time_point Now();
bool IsUnpackable(void* actor);
bool IsConvertible(void* actor);
void ReleaseFor(int slot);

// ---- prop_act_host_wait.cpp ----
void NoteHeadWaits(Slot& sl, WaitCause cause);   // the head stays: counted by cause, and the head's wait stamped
// After a serve: the head `headId` that was offered and still stands, named once per cause when it has waited long.
void SaySlowHead(uint8_t slot, Slot& sl, uint16_t headId);
void SayHeadLeft(uint8_t slot, Slot& sl, const Queued& q, const char* outcome);   // the head leaves the queue, answered
void SayLeft(uint8_t slot, const Queued& q, const char* outcome);   // an ask leaves the queue: said when it waited long

}  // namespace coop::prop_act_host::detail
