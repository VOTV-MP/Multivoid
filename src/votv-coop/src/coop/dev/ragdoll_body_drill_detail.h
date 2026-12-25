// coop/dev/ragdoll_body_drill_detail.h -- private to ragdoll_body_drill*.cpp: what the drill's modules share. See
// coop/dev/ragdoll_body_drill.h for the drill and its arms.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::ragdoll_body_drill::detail {

enum class Arm { Off, Body, Plush, Follow, Join, Join2, Skin, LongFlop, Hostile, Cost, Push };

// ---- the drill's plumbing (ragdoll_body_drill.cpp) ----------------------------------------------------------------------------
Arm ArmOf();                 // the row, resolved once
const char* ArmName();
bool IsHost();
int MySlot();                // 0 the host, 1 the first client, 2 the observer
void* Local();               // the live local player or null
uint64_t NowMs();
coop::net::Session* Session();
bool Finished();
void Fact(const char* fmt, ...);
// The verdicts, each said once and ending the arm: FAIL where a check is decided, INVALID for a bound, PASS by the host.
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
void Pass(const char* fmt, ...);
// The viewer's fresh poses of `slot` (the puppet drive's announce): a count that only grows, read to know a pose came after an event.
uint32_t PosesOf(int slot);

// The markers (drill_marker::Tag::kRagdoll). A token is word<<24 | round<<16 | arg. A client's goes to the host;
// the host's goes to `toSlot`.
enum class Word : uint8_t { Ready = 1, Go, Risen, Enough, Done, GetUp, Hold, Next, Staged, kCount };
void Tell(Word w, int toSlot, int round, int arg = 0);
// Whether `w` of `round` has been heard (sticky for the arm's life), and its arg.
bool Heard(Word w, int round, int* arg = nullptr);

// The player's own auto get-up and the setting the game copies it from (save_main.settings), both saved at the arm's start and given
// back at its end (ue_wrap AutoRagdollGetup, profile). False after an INVALID: at the arm's start the two read different, so a
// previous run's value persisted and neither is an original to give back; nothing was written.
bool SetAutoGetup(bool on);
// One line of the flag's state: the player's own and save_main.settings' it is copied from, read now. `what` says when, `where` the
// flag's slot (empty or null: not said).
void SayAutoGetup(const char* what, const char* where = nullptr);

// ---- the viewer's judge (ragdoll_body_drill_view.cpp) -------------------------------------------------------------------------
struct ViewSpec {
    int slot = 0;             // the fallen peer's slot
    bool plush = false;       // the display the arm expects
    bool judgeMotion = true;  // body: the fall's mechanism, limb bend and the follow's rest are judged (not for a join, whose body starts
                              // lying, nor the follow arm, which judges the pull's place)
    bool lyingAtArm = false;  // the fallen peer is down before the viewer arms (a join): no fall seen 2 s after arming is the staging, INVALID
    bool snapshot = true;     // the puppet stands at arm time: its Mesh's relative transform is the recover check's reference
    bool settle = false;      // a rounds arm: the body is judged at the settled event (3 s after the follow's rest latch closed), and a
                              // fall that does not settle within 10 s of the rise is INVALID; false: judged at the end
    float riseMaxCm = -1.f;   // the rise's place: the body's pelvis (XY, as the product read it right after placing) or the plush
                              // (3D) from the streamed pelvis (negative: not judged)
    bool skinMidFall = false; // the skin arm's third round: the sender changes skin after the rise, and the body must keep falling
    float riseAboveMaxCm = -1.f;  // the rise's height: the body's pelvis above the streamed pelvis (as the product read it right after
                                  // placing); a live rise must not start the body in the air (negative: not judged)
    float endMaxCm = 40.f;    // the end's place: the body's pelvis from the streamed pelvis in XY
};
enum class ViewEvent { Risen, Enough, Ended, Recovered };
void ViewArm(const ViewSpec& spec);
void ViewTick();
void ViewReset();
bool ViewTake(ViewEvent e);   // true once per event
bool ViewRestNeverJudged();   // this peer judged the motion of at least one rise of the arm and none of them reached 3 s of the sender at rest
bool ViewFalling();           // the display is shown and the end has not come
void* ViewMesh();             // the displayed body's own Mesh while falling, else null

// ---- the joints' stretch (ragdoll_body_drill_joints.cpp): reported, never judged ---------------------------------------------------
void JointsBind(void* mesh, uint64_t now);   // at the rise: each constraint's two bones' distance, the bind
void JointsSample(void* mesh, uint64_t now, uint64_t followLastWriteMs);  // each tick of the fall
void JointsReport();                         // at the body verdict: the joints over 3 cm and the worst one
void JointsReset();
void SayAssetSettings();                     // once: the asset's projection settings and the bodies' solver iteration counts

// ---- the sender's side (ragdoll_body_drill_drive.cpp, _stand.cpp) -------------------------------------------------------------
bool LandOnLandscape(void* local, ue_wrap::FVector* at);
bool LocalRagdolling();

// A skin's outfit on `body`, judged where the skin wears one (ragdoll_body_drill_outfit.cpp); true for every other skin. False
// after a verdict.
bool JudgeOutfit(void* body, const std::string& skin, const char* when);
// The follow arm's verb: the local plush moved 3 m to a floor-traced point, velocities zeroed. False when no floor was found.
bool MovePlushAway();

// ---- the arms ------------------------------------------------------------------------------------------------------------------
void RoundsTick();                       // body, plush, follow, skin (ragdoll_body_drill_rounds.cpp)
void RoundsReset();
void JoinTick();                         // join, join2, longflop (ragdoll_body_drill_join.cpp)
void JoinReset();
void JoinMilestone(const char* milestone);
void HostileTick();                      // hostile (ragdoll_body_drill_hostile.cpp)
void HostileReset();
void CostTick();                         // cost (ragdoll_body_drill_cost.cpp): the host alone; the bodies spawned, risen and judged by frame time
void CostReset();                        // the spawned bodies destroyed and the console variables given back, once
void PushTick();                         // push (ragdoll_body_drill_push.cpp): the host falls, the client beside it is measured
void PushReset();                        // the host's world.ragdoll_plush pin given back, once
bool CheckAsset();                       // false after a Fail; its success is also where the clamp counters are read as the arm's start
                                         // (ragdoll_body_drill_asset.cpp)
bool CheckHonest();                      // an honest arm's judge: false after a Fail when a pose was scaled down to a velocity cap since
                                         // the arm's start (the hostile arm does not call it)
bool Ready();                            // this peer's world is up and the peers' puppets stand in it

}  // namespace coop::dev::ragdoll_body_drill::detail
