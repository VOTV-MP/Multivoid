// coop/dev/building_state_drill_detail.h -- the building state drill's private seams between its files (src tree, not
// include/); see coop/dev/building_state_drill.h.

#pragma once

#include "coop/building/building_state.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::building_state_drill::detail {

constexpr const char* kTag = "building-state";

// The hit arms' lines are the swing's own: the Visibility channel mainPlayer_C::attack traces (TraceTypeQuery1), carried this far
// past the struck point as the host's judge carries its line (hit_judge's kPieceBeyondCm).
constexpr uint8_t kVisibilityChannel = 0;
constexpr float   kLineBeyondCm = 10.f;
constexpr float   kDegToRad = 0.017453292f;

// What each mark judges (the `step` of a building_state::Mark).
constexpr uint8_t kStepUnfinished = 1;  // h1: the unfinished wall stands with the host's key and transform
constexpr uint8_t kStepWall = 2;        // h1: the wall (built from the other unfinished wall) stands, health included
constexpr uint8_t kStepDamaged = 3;     // h2: the wall's health and crack are the host's after a damage
constexpr uint8_t kStepPoster = 4;      // h3: the poster stands with the host's transform
constexpr uint8_t kStepGone = 5;        // h5: the destroyed wall is gone
constexpr uint8_t kStepJoinWall = 6;    // h6: the wall built and damaged inside the join window stands once
constexpr uint8_t kStepSwapUnfinished = 7;  // h7: the unfinished wall the host will build from stands: it is synced
constexpr uint8_t kStepSwapWall = 8;        // h7: the wall it became stands once, and the unfinished copy is gone
constexpr uint8_t kStepJoinUnfinished = 9;  // h6: the first life's unfinished wall stands once in the rejoined world
constexpr uint8_t kStepJoinPoster = 10;     // h6: the first life's poster stands once in the rejoined world
constexpr uint8_t kStepJoinSwapWall = 11;   // h6: the wall h7 built stands once in the rejoined world
constexpr uint8_t kStepLife1Done = 12;      // h8 judged: every client's first life is over, the host lets the rejoin go
constexpr uint8_t kStepWallHit = 13;        // the hit arms: the wall a client's swing damaged stands with the host's health and crack
constexpr uint8_t kStepReplacedGone = 14;   // the hit arms: the wall the host destroyed to place it again is gone on the client

// The location, yaw and scale of an actor, as a mark carries them.
struct Pose {
    ue_wrap::FVector loc;
    float            yaw = 0.f;
    ue_wrap::FVector scale;
};

// ---- building_state_drill.cpp: shared state and reads ----

// A verdict said, and the drill over: a FAIL runs no later leg, and a second verdict is not said.
bool Done();
void Finish();
template <class... Args>
void End(coop::rig_verdict::Outcome o, const char* fmt, Args... args) {
    if (Done()) return;
    coop::rig_verdict::Say(kTag, o, fmt, args...);
    Finish();
}

// The drill is the green (a refused send is a bound: INVALID) and not a red that skips a send on purpose.
bool IsGreenArm();
// Any of the nail hit arms (nail_hit, _wall, _off, _single, _far, _air): the nail steps' geometry with the hit arms' swing
// (building_state_drill_nail_hit_host.cpp).
bool IsNailHitArm();
// The arms whose client claims a point the host must refuse: wall_hit_far and nail_hit_far a point past the crowbar's reach ("out
// of reach"), wall_hit_air and nail_hit_air a point off the struck one ("not on target"). IsForgeFarArm is the first pair.
bool IsForgeArm();
bool IsForgeFarArm();
// The arm's own name, as the host and the client name their steps in a line or a verdict: the nail hit arms' row value
// ("nail_hit" for the plain one).
const char* ArmName();
// The nail hit arms' bound: a step that waits this long for its event says INVALID, never a verdict. The client's wait for the
// host's plan is twice as long, so the host's own bound on its stuck phase speaks before the client's.
constexpr uint64_t kNailBoundMs = 420000;
constexpr uint64_t kNailPlanWaitMs = 2 * kNailBoundMs;
// The poster arm or its red: one client, the host's poster alone.
bool IsPosterArm();
// The host element id of a piece or prop actor, 0 when it has none.
uint32_t EidOf(void* actor);
// HOST: what the lane's send point (building_birth::dev::SentHook) said since the last ForgetSends, in order. HasSent says
// whether `op` for `eid` reached it (in a red arm: was skipped there). An op the host could not write is a FAIL in every
// arm; a send the transport refused while green leaves no client told, which is a bound: INVALID. False once either has
// ended the drill, so its caller runs no later leg.
void WatchSends();
void ForgetSends();
bool HasSent(uint8_t op, uint32_t eid);

// The angle between two headings in degrees, 0..180.
float AngleDiff(float a, float b);
// How many live pieces carry `key`; -1 when the world could not be walked.
int CountOf(const std::wstring& key);
// Where this client's signals are named: `base` and its own slot.
std::string Named(const char* base);

std::string Narrow(const std::wstring& w);
// 1 for the rejoined client's second life (the rig sets the variable for that process alone), else 0.
bool IsRejoined();
bool ReadPose(void* actor, Pose& out);
// Empty when `have` is the mark's pose (location 1 cm, yaw 0.5 degree, scale exact), else what differs.
std::string PoseDiff(const Pose& have, const coop::building_state::Mark& want);

// ---- building_state_drill_host.cpp ----

// The scale the wallbuilder gives its wall: the one h1 and the nail steps build with.
inline const ue_wrap::FVector kDrillWallScale{2.f, 0.2f, 1.f};

// A customWall_C built as h1 builds one (an unfinished wall at `at`, turned `yaw` degrees, of `scale`, then its buildWall); null
// when it did not stand. The nail steps' wall (n8) and the hit arms' long wall are made with it.
void* MakeWallAt(const ue_wrap::FVector& at, float yaw, const ue_wrap::FVector& scale);

// The mark that says `actor` stands as it does now at `step` (health and crack -1 where the piece has none to read; the crack
// only at the steps after a damage). SayMark sends it for `eid`; false, and an INVALID verdict, when it could not be sent.
coop::building_state::Mark MarkOf(uint8_t step, void* actor);
bool SayMark(uint32_t eid, const coop::building_state::Mark& m);

void HostTick(coop::net::Session& session);
// The slot's world was captured just now: the rejoin's capture is the one the host stages the join-window wall after.
void HostNoteCaptured(int slot);

// ---- building_state_drill_h8.cpp: the first client's h8, begun after its h7 ok, ticked until it says its verdict ----

void H8Begin();
void H8Tick();

// ---- building_state_drill_client.cpp ----

void ClientTick(coop::net::Session& session);
// A mark came off the wire (building_state::SetMarkReceiver), judged here, at the mark.
void ClientOnMark(const coop::building_state::Decoded& op);
// The copy of the mark's piece stands as the mark says (`leg` names a verdict); the copy of a gone piece is not there.
bool JudgeStands(const coop::building_state::Decoded& op, const char* leg);
bool JudgeGone(const coop::building_state::Decoded& op, const char* leg);

// The rug arm (rug and its reds, one client; the wall steps do not run), and rug_alone, a host with no guest.
bool IsRugArm();

// ---- building_state_drill_hit_host.cpp and _hit_client.cpp: the hit arms run in place of the wall's steps ----

namespace hit {
void HostTick(coop::net::Session& session);
void ClientTick();

// The host's reading of the intents a client's swings send, for any target element id (the wall's, or a nail's for the nail hit
// arms). WatchTarget points the host's judge-observer at `eid`; the rest read what it saw: whether any was served, the first
// refusal that is no timing one ("no eye" and "not facing" are swung again), and the counts as a line.
void WatchTarget(uint32_t eid);
bool ServedSeen();
const char* BadReason();
std::string JudgedText();
// A forge arm's verdict, said once the host's judge has spoken on the target's intent for a reason that is no timing one, and
// the client told to stop swinging: PASS on the arm's refusal, FAIL on a served swing or another refusal. False while it has not.
bool JudgeForge();
// The plan the client walks and aims by: the target's element id, where it stands, and the point it strikes. TellJudged is the
// host's word that its judge has spoken on `eid`, which stops the client's swings.
void TellPlan(uint32_t eid, const ue_wrap::FVector& stand, const ue_wrap::FVector& target);
void TellJudged(uint32_t eid, const char* what);
}  // namespace hit

// ---- building_state_drill_nail_host.cpp and _client.cpp: the nail steps (n1..n9) run in place of the wall's ----

namespace nail {
// What each nail mark (op 5) judges (the `step` of a building_state::NailMark). The first client judges steps 1..11, the
// rejoined client 14 and 15; steps 3 and 6 are a go and a setup, not judgements, and step 13 tells both clients that the
// first life is done.
constexpr uint8_t kStepPair = 1;        // n1: the pair's copy links to its two mirrors, attached as the host's, no tie
constexpr uint8_t kStepHostCarry = 2;   // n2: the host carried box A and let go: the pair follows
constexpr uint8_t kStepClientGo = 3;    // the first client takes box A and carries it (n3's act)
constexpr uint8_t kStepClientCarry = 4; // n3: the client's carry ended: the pair follows
constexpr uint8_t kStepBroken = 5;      // n4: the host ran the broken body: the copy is broken and attached as the host's
constexpr uint8_t kStepPair2 = 6;       // n6's pair stands and its copy links (no judgement)
constexpr uint8_t kStepEndGone = 7;     // n6: the pair's B was destroyed: the nail is gone, one drop stands
constexpr uint8_t kStepSingle = 8;      // n7: a single nail carried with its box: the copy rode the box's mirror
constexpr uint8_t kStepHammer = 9;      // n7: addDamage paired it: the copy's ends are both mirrors, no tie
constexpr uint8_t kStepPinned = 10;     // n8: a box nailed into the Landscape holds still under a push
constexpr uint8_t kStepPinnedWall = 11; // n8: a box nailed to a wall the host built holds still under a push
constexpr uint8_t kStepLife1Done = 13;  // the host staged the join; every client's first life is over
constexpr uint8_t kStepJoinFirst = 14;  // n9: the first pair, broken, stands once in the rejoined world
constexpr uint8_t kStepJoinNew = 15;    // n9: the pair nailed in the join window stands once

void HostTick(coop::net::Session& session);
// The nail hit arms' host tick (building_state_drill_nail_hit_host.cpp), run in place of n1..n9's.
void HitHostTick(coop::net::Session& session);
// The slot's world was captured just now: the rejoin's capture is the one the host nails the join-window pair after.
void HostNoteCaptured(int slot);
// The client in `slot` has posted the peer signal `<base>-<slot>`.
bool PeerSaid(const char* base, int slot);
// The slot's world is ready, its props' join bracket is closed and its late window is shut.
bool SlotReady(coop::net::Session& s, int slot);
// A nail mark came off the wire: queued for the judge, which waits on the named product events.
void ClientOnMark(const coop::building_state::Decoded& op);
void ClientTick();
}  // namespace nail

// ---- building_state_drill_rug_host.cpp, _rug_client.cpp and _rug_alone.cpp: the rug steps run in place of the wall's ----

namespace rug {
// What each rug mark (op 4) judges. The first client judges up to kStepTaken, the rejoined one the three kStepJoin.
constexpr uint8_t kStepLaid = 20;       // r1: a rug the host laid stands as the host's, and its roll is gone
constexpr uint8_t kStepLaidLast = 21;   // r1: the same for the last of the three; the client answers
constexpr uint8_t kStepPicked = 22;     // r2: the picture the host picked is the copy's
constexpr uint8_t kStepRefuse = 23;     // r3: the client makes each of its own lay, take-up and picker calls
constexpr uint8_t kStepTaken = 24;      // r4: the rug the host took up is gone and its roll stands
constexpr uint8_t kStepLife1Done = 25;  // the first life is over: the host lets the rejoin go
constexpr uint8_t kStepJoinFirst = 26;  // r5: the first rug stands once in the rejoined world
constexpr uint8_t kStepJoinGone = 27;   // r5: the rug taken up after the join's cut is gone and its roll stands
constexpr uint8_t kStepJoinNew = 28;    // r5: the rug laid after the cut stands once, and the counts are the host's

void HostTick(coop::net::Session& session);
// The slot's world was captured just now: the rejoin's capture is the one the host takes up and lays after.
void HostNoteCaptured(int slot);
// rug_alone, on a thread of its own: lay, take up, lay again, save, reload, and the rugs are as they were.
void RunAlone();
void ClientJudge(const coop::building_state::Decoded& op);
// Whether a rug mark waits for a mirror that no op before it on the lane brings (a roll, a rug's copy).
bool ClientWaits(const coop::building_state::Decoded& op);

// Shared reads of the current world, game thread: the standing rugs (false when the world cannot be walked), how many rugs
// and how many rug rolls (-1 then), and the live prop of an element id (null while none is bound).
bool Rugs(std::vector<void*>& out);
int CountRugs();
int CountRolls();
void* PropOf(uint32_t eid);
bool CallAction(void* piece, uint8_t action);  // the piece's actionOptionIndex, as the player's E menu calls it
// A rug's class, type and picture file name (in hex) as one line, and what differs from the host's (empty when none).
std::string FactsOf(void* rug);
std::string FactsDiff(void* rug, const std::string& facts);
std::string HexOf(const std::wstring& name);
// The peer signal the host writes beside a mark: what the mark's op does not carry.
std::string SignalName(uint8_t step, uint32_t eid);
// Whether the world's rule lets custom pictures show; INVALID said when it does not.
bool ShowsCustomPictures();

// The host's own staging and acts, game thread.
// A file name no list holds, in Cyrillic: the record must carry it whole.
constexpr const wchar_t* kPickedName = L"\u043a\u043e\u0432\u0451\u0440-\u043a\u043e\u0442.png";
// A rug roll lying on the floor. A plain one gets the name `rug_<type>`, the one its type is read from; a custom one keeps
// its own name, and takes `picture` as its file name when one is given.
void* SpawnRoll(bool custom, int lane, int type, const wchar_t* picture);
// The rug its lay of `roll` made, the roll its take-up of `rug` made; null, and `why` said, when it did not do its whole work.
void* LayOwn(void* roll, bool custom, std::string& why);
void* TakeOwn(void* rug, std::string& why);
}  // namespace rug

}  // namespace coop::dev::building_state_drill::detail
