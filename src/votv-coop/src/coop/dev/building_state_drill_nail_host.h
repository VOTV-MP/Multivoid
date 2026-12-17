// coop/dev/building_state_drill_nail_host.h -- the private seam between the nail steps' two host files (src tree, not
// include/): building_state_drill_nail_host.cpp holds the order of the steps, building_state_drill_nail_acts.cpp the acts they
// are made of (the boxes, the nail, the marks, the walk to the base bed that the client's half shares); see
// coop/dev/building_state_drill.h.

#pragma once

#include "building_state_drill_detail.h"
#include "constraint_join_drill_detail.h"  // the carry of a box by the bot director

#include "coop/dev/director/director.h"
#include "coop/dev/drill_ground.h"
#include "coop/element/death_seam.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace coop::dev::building_state_drill::detail::nail::host {

constexpr const char*    kLog = "[BUILDING-STATE-DRILL] [nail H]";
constexpr const wchar_t* kDropClass = L"prop_nail_C";
constexpr float    kLiftCm = 60.f;          // a spawn's lift above the measured floor, so each box falls to rest
constexpr float    kHeldCarryCm = 200.f;    // n7: the single box is carried this far
constexpr float    kHeldNailCm = 110.f;     // n7: the held nail's length, as N1's and N6's nails run: it reaches well past its box
constexpr float    kBox2PastTipCm = 5.f;    // n7: the second box's centre stands this far past the nail's tip along its segment
constexpr float    kHeldAheadCm = 150.f;    // n7: the footprint's centre is this far west of the box's start: the square (half 250)
                                            // spans the start and the nail on its east side and the whole carry on its west side
constexpr int      kPairTries = 4;          // a pair whose nail ends on something else is torn down and set at a new spot, this often
constexpr float    kDropWithinCm = 100.f;   // the host's drop stands this near the spot its nail was destroyed at
constexpr int      kQuietTicks = 60;
constexpr uint64_t kBoundMs = 420000;       // a bound says INVALID, never a verdict
constexpr uint64_t kPollMs = 250;           // the object-array walks (a ground spot) are made this often at most

// A box the steps act on: the prop lane's element id, its rest, and whether its row has closed since the last ClearEnded.
struct Box {
    ue_wrap::CachedObjRef ref;
    uint32_t              eid = 0;
    coop::dev::drill_ground::Settle rest;
    bool                  ended = false;
};

// What the steps hold between ticks.
struct State {
    uint64_t phaseMs = 0, polledMs = 0;
    Box      box[2];                       // the pair or the single box the step acts on
    size_t   nb = 0;
    void*    boxCls = nullptr;
    void*    nailCls = nullptr;
    ue_wrap::CachedObjRef nail;            // the nail the step acts on
    uint32_t nailEid = 0;
    ue_wrap::CachedObjRef wall;            // n8's wall half: the wall the box is nailed to
    uint32_t wallEid = 0;
    ue_wrap::CachedObjRef nail1, p1[2];    // n1's nail and pair: they stand to the end, and the rejoined client is shown them
    uint32_t nail1Eid = 0;
    coop::dev::constraint_join_drill::detail::CarryAct carry;
    bool     carryDone = false;
    bool     watchRelease = false;         // n3: the first client's release of box A is the let-go
    bool     letGo = false;
    ue_wrap::FVector spot{};               // n6: where the nail was destroyed; n8: where the pinned box starts
    int      landTry = 0;
    ue_wrap::FVector pairSpot{};           // where the pair (n7: the single box) now standing was set down, as FindGround returned it
    ue_wrap::FVector refused[kPairTries];  // spots whose pair was nailed to something else: no new pair goes near them
    int      nRefused = 0;
    bool     nailDead = false;             // n6: the death seam fired for the host's nail (set by OnNailEnd)
    bool     box2Replaced = false;         // n7: box 2 was set again on the tip's floor once, after it settled off the nail's line
    int      captureSlot = 0;
    std::shared_ptr<coop::director::BackgroundWalk> bedWalk;   // the host's walk to the base bed, before n1
};
extern State g;

// A bound said INVALID when `what` has not come within kBoundMs of the phase's start; true when it said so.
bool Bounded(uint64_t now, const char* what);
// True at most every kPollMs: the object-array walks a step makes are paced by it.
bool Due(uint64_t now);

void SetBoxes(void* a, void* b);
// Every box is alive and its prop element id is read; false says INVALID.
bool Refresh();
bool AllBound();
bool AllClosed();
// Every box has stood still for `ticks` ticks (each box's own count advances every call).
bool AllStable(int ticks);
void RestartRest();
bool AllEnded();
void ClearEnded();
// prop_drive_host's End listener and remote_prop's release listener.
void OnEnd(uint32_t eid, uint32_t gen);
void OnRelease(uint32_t eid, uint8_t slot);
// The death seam's handler for building pieces: the end of the host's nail is the n6 mark's first event.
void OnNailEnd(const coop::element::death_seam::Death& death);

// The mark that says the nail `nl` (null: it is gone) and the actors `a` and `b` stand as they do now; false says INVALID.
bool SayNail(uint8_t step, void* nl, uint32_t nailEid, void* a, void* b, uint32_t dropEid = 0);

// The director starts walking this peer to the base bed anchor (coop::shelter_spot's bed target), `who` named in its lines. Null
// says INVALID: the world has no bed anchor. A walk from the KPP gate is placed at the anchor by the director's stage.
std::shared_ptr<coop::director::BackgroundWalk> StartBedWalk(const char* who);
// 0 while `walk` walks, 1 once it reached the anchor, -1 when it ended without (INVALID said, with the director's reason).
int BedWalkState(coop::director::BackgroundWalk& walk, const char* who);

// Level open ground, away from every spot a pair was refused at. `eastCm` shifts the returned spot east of the footprint's
// centre (n7: the carry runs west from the spot, so the clear square must lie west of it).
bool FindGround(ue_wrap::FVector& spot, float eastCm = 0.f);
bool SpawnPair(const ue_wrap::FVector& spot, const char* tag);
// The pair at rest with its drives closed and its element ids read. False while it settles (and when a bound ends it).
bool Rested(uint64_t now, const char* what);
// How a pair's nailing ended: Nailed (the nail's two ends are the pair), Again (its ends were something else: the nail and
// the pair are destroyed and the spot refused, so the step sets a new pair), Ended (INVALID said: the nail did not go in, or
// kPairTries spots were refused).
enum class Nailed { Yes, Again, Ended };
Nailed NailPair(const char* tag);
// The grab's own precondition for the carry of box A (g.box[0]) toward kCarryAway: a trace from the eye at the carry's stand point
// to box A's bounds centre. Clear: it reaches box A (the held `nail`, null for a pair not yet nailed, is ignored). Again: it
// struck something else, so the nail and every box are destroyed and `spot` (the spot FindGround returned, unshifted) is
// refused; the step sets a new one. Ended: INVALID said (a read failed, or kPairTries spots were refused).
enum class Sight { Clear, Again, Ended };
Sight CheckGrabSight(const char* tag, const ue_wrap::FVector& spot, void* nail);
// The nail's element id is read and its birth has been sent.
bool BirthSent();
void BeginCarry(float cm);
// The carry has ended, every box's row has closed after the let-go and the set rests: true when the mark may go.
bool CarryRested(uint64_t now, const char* what);
bool RunBrokenBody(void* nl);
bool CallDamage(void* nl);
bool PlaceSecondBox();
// n7: where the nail's segment runs, from its own n(): `a` is its head (where it was driven in), `b` its tip.
bool SegmentOf(void* nl, ue_wrap::FVector& a, ue_wrap::FVector& b);
// n7: whether the nail's segment (the hammer's re-trace) passes through box 2's bounds. On: it does. Replaced: it did not, and
// box 2 was set again on the floor under the nail's tip (check again once it rests). Ended: INVALID said (the second miss
// names its numbers).
enum class Line { On, Replaced, Ended };
Line CheckBox2Line();
bool FindLandscape(ue_wrap::FVector& at);
bool NailDown();
// n8's wall half: a wall built as h1 builds one, standing on the floor `spot` names (it is held in g.wall).
bool SpawnWall(const ue_wrap::FVector& spot);
// The wall's birth has been sent: a box is spawned on the wall's face side, to fall and rest against it.
bool BoxByWall();
// The box at rest: the nail through it along the wall's normal into the wall, by the projectile verb. Ends INVALID when it does
// not pin the box or its B end names no element.
bool NailWall();
bool SpawnLooseBoxes(const ue_wrap::FVector& spot);

}  // namespace coop::dev::building_state_drill::detail::nail::host
