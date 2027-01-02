// coop/dev/atv_seat_drill_detail.h -- private to the ATV seat drill: the roles, the verdict and the waits (atv_seat_drill.cpp), the
// step machinery the peers run in lockstep (atv_seat_drill_steps.cpp), the reads that judge the rows and the bodies
// (atv_seat_drill_reads.cpp), the riders' acts (atv_seat_drill_client.cpp) and the driver's and the host's (atv_seat_drill_host.cpp).
// Every read hops to the game thread for the engine; every step is called from the drill's own thread and returns false when the
// run ended (a verdict was said here or on another peer) or the step could not be reached.
#pragma once

#include "coop/dev/atv_drive.h"
#include "coop/interactables/atv_drill_events.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <functional>
#include <string>

namespace coop::dev::atv_seat_drill::detail {

namespace DE = coop::atv_drill_events;
namespace PS = harness::autotest::peer_signal;
namespace AD = coop::dev::atv_drive;
using AD::OnGt;

inline constexpr const char* kTag = "atv-seat";
inline constexpr uint8_t kFree = 0xFF;   // a free passenger row

// The peers: the host and the clients in slots 1 and 2, the second client in the three-peer run only. A role is its peer slot.
enum Role : int { kHost = 0, kC1 = 1, kC2 = 2 };
const char* RoleName(Role r);
Role MyRole();
bool Trio();    // the row runs the three-peer flow (`trio`, or its red)
bool Crash();   // the row runs the three-peer crash (`crash`, or its red)
int Peers();    // the peers that take part: 3 in the three-peer flow, else 2

inline constexpr float kRigidCm = 5.f;       // a rider's place against its seat's, at most
inline constexpr float kTopFraction = 0.9f;  // the share of the ATV's top speed that step 8's drive reaches

inline constexpr int kJoinS = 480;     // a peer's boot, join and world load
inline constexpr int kSignalS = 240;   // a step of another peer
inline constexpr int kWalkS = 420;     // another peer's director walk
inline constexpr int kRideS = 240;     // the host's kerfur walks to the ATV and sits
inline constexpr int kRejoinS = 480;   // the first client's restart, boot and join
inline constexpr int kEventS = 60;     // a decision event of one step
inline constexpr int kRestS = 60;      // the ATV, or a player, comes to rest

// The three passenger rows as a table holds them: a peer slot, or kFree.
struct Rows {
    uint8_t seat[3] = {kFree, kFree, kFree};
};
Rows MakeRows(uint8_t a, uint8_t b, uint8_t c);
std::string RowsText(const Rows& r);

// The run's shared facts: the drill's ATV and its key's record tag, and the ATV's top speed on the host's first straight.
extern std::wstring g_key;
extern float g_topCmPerS;
int32_t Tag();
std::string Narrow(const std::wstring& w);   // the key as a signal's text (keys are ASCII)

// The run from the first join to the last step, for the role this peer plays (atv_seat_drill_script.cpp).
bool RunHost();
bool RunClient(Role me);
bool CrashSteps();   // the `crash` run's steps, on every peer (atv_seat_drill_crash.cpp)

// ---- the verdict and the waits (atv_seat_drill.cpp) ----

bool Aborted();
// FAIL at `step`; `red` names the red this FAIL is the expected end of, said only when that red is the row's value.
void Fail(const std::string& step, const char* red, const std::string& why);
void Invalid(const std::string& why);
void StepPass(const std::string& step, const std::string& what);
void Pass(const std::string& what);   // the run's end: PASS, said by the host

// Polls `fn` each step: 1 done, 0 not yet, -1 stop (a verdict was said). False when the run ended, `fn` stopped it or the bound
// passed (INVALID said).
bool PollFn(const char* what, int boundS, const std::function<int()>& fn);
// Waits for a peer's mark, saying first what it waits for.
bool AwaitMark(const std::string& name, std::string& out, int boundS);
// A mark: `<id>_<what>`.
std::string Mk(const std::string& id, const char* what);

// ---- the step machinery (atv_seat_drill_steps.cpp) ----

// The host opens step `id`: its prep is done and the acting peer may act. Everyone else waits for it.
void Go(const std::string& id);
bool AwaitGo(const std::string& id);
// The acting peer says its act is done and what came of it; the host waits for that.
void ActDone(const std::string& id, const std::string& text);
bool AwaitAct(const std::string& id, std::string& text);
// The host's mark that the step's act is done: every peer then decides.
void Done(const std::string& id);
// Which block a client decides on when it is not the first it applies after reading the done mark: the blocks from `cursor`, and
// with `changed` only the first whose rows differ from `before`. A client that drives has its stream re-sent to the others and
// never to itself, so the block its row change brings is the one it decides on.
struct Since {
    uint32_t cursor = 0;
    bool changed = false;
    Rows before;
};
// Every peer: reads the step's done mark, decides the rows and the bodies against `expect` (FAIL at `step`, naming `red`), says
// its ok mark.
bool Settle(const std::string& id, const std::string& step, const Rows& expect, const char* red, const Since* since = nullptr);
void SayOk(const std::string& id);   // this peer's ok mark of step `id`
// The host waits for every other peer's ok mark of step `id`.
bool AwaitOks(const std::string& id);

// The first record of `e` after `cursor` for which `pred` holds; the cursor is left past it.
bool NextRec(DE::Event e, uint32_t& cursor, const std::function<bool(const DE::Rec&)>& pred, DE::Rec& out);
// The rows a client's kPassengerRows record carries.
Rows RowsOfRecord(int32_t packed);

// ---- the reads (atv_seat_drill_reads.cpp) ----

// The rows this peer holds for the ATV: the host's table, a client's copy of it.
bool ReadRows(Rows& out);
// This peer's view of every other peer's body, and its own seat, against `rows`: Ok, NotYet while a body does not exist or shows a
// ragdoll, Wrong with `why`. The driver is not judged: it sits in the driver's seat, which no row names.
enum class Bodies { Ok, NotYet, Wrong };
Bodies CheckBodies(const Rows& rows, std::string& why);

// After the ATV's end: no entry of it is held and no seat is, here (the player) or in a body of another peer.
bool CheckRetired(std::string& why);

struct SitReads {
    float atvVelocity = -1.f, atvRoot = -1.f, atvUpDot = -2.f, playerSpeed = -1.f;
};
// What the game's `sit` compares, and the player's own speed. Game thread.
SitReads ReadSitReads();
std::string SitReadsText(const SitReads& r);

// The local player's place in the ATV root's axes. False when it or the ATV does not read. Game thread.
bool ReadRooted(ue_wrap::FVector& rooted);
bool LocalSeated();                 // sittingOn is set. Game thread.
bool ReadRoot(ue_wrap::FVector& at, ue_wrap::FRotator& rot, float& speed);   // the ATV's root, game thread
float Between(const ue_wrap::FVector& a, const ue_wrap::FVector& b);   // the distance between two places

// ---- the riders' acts (atv_seat_drill_client.cpp) ----

// The rider walks beside the ATV (the director) and stands at rest; INVALID is said when it cannot.
bool Stage();
// The rider staged and the use key pressed at the ATV asking seat `ask` (the press goes through device_occupancy's use PRE, the
// seam a player's own press reaches). False when the run ended or an INVALID was said.
bool PressSeat(const std::string& step, uint8_t ask);
// PressSeat and the wait until the rider sits and has settled at a seat's place. A sit that did not take after the host's accept is
// a FAIL at `step` with the sit's reads. False when the run ended or a verdict was said.
bool Board(const std::string& step, uint8_t ask);
// The rider's own copy of a kerfur stands on the line from it to seat `seat`, met by the object types the game's sit asks of.
bool KerfurInTheWay(int seat);
bool AtASeat();   // the player's place in the ATV's axes is at one of the three seats' places
// A leave of the rider's own seat by the game's get-off key, a ragdoll, a death or the mod's teleport; `leavesSent` is how many leaves
// this machine sent the host while it ran. False when the run ended or an INVALID was said.
enum class Leave { Key, Ragdoll, Death, Teleport };
bool LeaveBy(Leave how, int& leavesSent);
// The death revive the last `Leave::Death` started has ended and the player lives again.
bool AwaitRevived();
// The game's own teleport call from a seat, with no leave first, said as a line: measured, judged by nothing.
bool RawTeleport();
// This machine's seat given up with no verdict on it (the drill's own put-away of a rider it measured).
void StandDown();
// The local player does not sit.
bool Standing();

// ---- the driver's acts, on whichever peer drives (atv_seat_drill_host.cpp) ----

bool SitDriver();                 // the driver's seat taken by the game's seat verb; true when the table seats this peer
bool Park();                      // the brake on and the ATV at rest
bool DriveTo(float cmPerS);       // the throttle down until the root's speed passes `cmPerS`, then up and braked
bool DriveStraight();             // the throttle down for one straight of the lane, then up and braked
// The ATV put back where its straight began by the game's own teleport of it, then braked. An unsteered reverse ends anywhere,
// a stone the ATV then rocks on included.
bool ReturnTo(const ue_wrap::FVector& start, const ue_wrap::FRotator& rot);

// ---- the host's acts (atv_seat_drill_host.cpp) ----

bool HostSpawnAtv();        // the drill's ATV, born clear of the players and a lane ahead; g_key set; INVALID when no place has one
bool HostSeatAndRun();      // walks to the ATV, takes the driver's seat, the first straight, put back and parked
bool HostLeaveSeat();       // the driver's leave by the ATV's own key
bool HostSitAgain();        // the driver's seat taken again
bool HostJudgeRows();       // step 3: the first client's sit judged in-process on a test ATV with rows held by nobody
bool HostRefusesTp();       // step 5: the /tp order on the seated first client, which must answer Seated
bool HostKerfurRides();     // the host's kerfur seated on the drill's ATV
bool HostStandsKerfur(int seat);   // a kerfur stood between the first client and seat `seat`, the same one each time
bool HostDestroys();        // the drill's ATV destroyed

}  // namespace coop::dev::atv_seat_drill::detail
