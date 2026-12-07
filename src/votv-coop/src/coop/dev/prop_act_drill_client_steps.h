// coop/dev/prop_act_drill_client_steps.h -- the act drill's client step machine's state and step-end words, shared by
// prop_act_drill_client.cpp (the machine) and prop_act_drill_client_steps.cpp (the steps that wait on the host's word
// after the act). Private to the act drill.

#pragma once

#include "coop/dev/prop_act_drill.h"

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace coop::dev::prop_act_drill {

enum class CStep : uint8_t { Arm, AwaitReady, Resolve, Fill, Walk, AwaitGather, ClearHand, Grab, AwaitDriven,
                             AwaitReply, AwaitContents, AwaitPoison, AwaitCopy, AwaitUpright, AwaitDrop, AwaitBlast, AwaitMint, HoldTilt, Say,
                             Finale, Done };

constexpr uint64_t kCopyBoundMs = 30000;   // a snack arm: the act's end to this client's copies showing the host's state
constexpr uint64_t kHoldBoundMs = 30000;   // the mirror-spill arm: the hang to enough refused ticks (bound: INVALID)
constexpr uint64_t kDropBoundMs = 30000;   // a drop row: the call to the hand being empty and the intent being sent
constexpr uint64_t kStandBoundMs = 60000;  // a step's end to the player standing again (a bound only says INVALID)

extern CStep g_cstep;                                   // the machine's step
extern uint64_t g_cNextMs;                              // the next poll of the step that waits
extern size_t g_crow;                                   // the row the machine is on
extern coop::element::ElementId g_ceid;                 // the step's target's eid
extern ue_wrap::CachedObjRef g_mirror;                  // the step's target
extern std::string g_readyRest;                         // the text after the host's ready line's eid
extern std::unordered_set<coop::element::ElementId> g_mirrorsBefore;   // an unpacked row: the prop mirrors held before the act
extern size_t g_freshContents;                          // the unpacked row's contents that arrived
extern int g_poisonBefore;                              // foodPoison entries live before the poisoned content's bite
extern uint32_t g_intentsBefore;                        // a drop row: the drop intents this client had sent before the call

void CEnter(CStep s);
bool CExpired(uint64_t bound);
void ClientFail(const detail::Row& row, const std::string& why);
void ClientInvalid(const detail::Row& row, const std::string& why);
void ClientPass(const detail::Row& row, const char* what);

// The steps (prop_act_drill_client_steps.cpp), one call per poll from the machine's switch.
void StepAwaitContents(const detail::Row& row, void* player, uint64_t now);
void StepAwaitPoison(const detail::Row& row, void* player, uint64_t now);
void StepAwaitCopy(const detail::Row& row, void* player, uint64_t now);
// The mirror-spill row: its hung mirror's own tick is refused and none ran, for enough ticks.
void StepHoldTilt(const detail::Row& row);
// A drop row: the hand is empty and the drop's intent has gone to the host, which ends the step.
void StepAwaitDrop(const detail::Row& row, void* player, uint64_t now);
// An Exploded row: BlastBaseline takes the explosion lane's applied and dropped counts just before the use's call; the step
// waits for the host's explosion to be applied here (a refused one is a FAIL) and this client's copy of the box to be gone.
void BlastBaseline();
void StepAwaitBlast(const detail::Row& row, void* player, uint64_t now);
// A Minted row: MintBaseline takes this client's live snowmen just before the use's call; the step waits for one more,
// the host's mirrored here, and this client's copy of the snowball to be gone.
void MintBaseline();
void StepAwaitMint(const detail::Row& row, void* player, uint64_t now);
// After a step's verdict went out and another row follows: waits for mainPlayer.isRagdoll to clear, then says the line the host
// waits on before it places the next row, and moves to it.
void StepAwaitUpright(const detail::Row& row, void* player);

}  // namespace coop::dev::prop_act_drill
