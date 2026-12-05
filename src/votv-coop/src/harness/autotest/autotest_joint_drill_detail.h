// harness/autotest/autotest_joint_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the joint drill's
// files share. autotest_joint_drill.cpp holds the helpers, the prelude and the thread; autotest_joint_drill_host.cpp the
// host's fixture and judgements; autotest_joint_drill_client.cpp the clients' verbs and reads. Game thread for every read
// of the engine; the runners are on the drill's own thread.
//
// Every verdict is decided by an event: a client's marker sent behind its own ask on the one ordered stream lands after
// the ask, so the host judges once its queues are empty; a host's marker sent behind its own words lands after them, so a
// client reads its copies there (a copy not bound yet takes its held word at its bind, which the read waits for). A bound
// passing says INVALID.

#pragma once

#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace harness::autotest::joint_drill {

enum class Arm : uint8_t { Off, Weld, Strut, Glue, Bottle, Join, Forged };
Arm CurrentArm();
const char* TagOf(Arm a);   // "joint-<arm>"

inline constexpr int kStepSec = 120;
inline constexpr int kWalkSec = 300;
inline constexpr int kJoinSec = 900;         // client 2 joins after slot 1's window and loads the world
inline constexpr float kAheadCm = 220.f;     // the fixture stands this far in front of the host
inline constexpr float kApartCm = 70.f;      // its props this far apart
inline constexpr float kReachCm = 120.f;     // a client's walk ends this near a prop
inline constexpr float kAwayCm = 2000.f;     // the forged arm's client walks to a navmesh point this far from block A
inline constexpr float kStopSlackCm = 300.f;
inline constexpr float kMinAwayCm = 1500.f;  // past the judge's reach 200, a block's bounds and the pose pad 600
inline constexpr uint32_t kTicksSeen = 5;    // a bottle copy's ticks refused before its client reads its points

// The markers' tokens (drill_marker Tag::kJoint): a client's, sent behind its ask; the host's, behind its words.
inline constexpr uint32_t kWelded = 1, kStrutted = 2, kForged = 3, kTicked = 4, kBottled = 5;
inline constexpr uint32_t kWeldDone = 11, kStrutDone = 12, kGlueDone = 13, kJoined = 14, kBottleDone = 15;

// The fixture's props by element id (0 for one the arm does not drop): the host's `placed` text.
struct Fixture {
    uint32_t a = 0, b = 0, c = 0, d = 0, bottle = 0;
};
std::string FixtureText(const Fixture& f);
bool ParseFixture(const std::string& t, Fixture& f);

inline constexpr const wchar_t* kBlock = L"prop_cinderblock_C";
inline constexpr const wchar_t* kBottle = L"prop_glue_C";
inline constexpr const wchar_t* kMaker = L"prop_gstMaker_C";

void* PropOf(uint32_t eid);
float Dist3(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
// A weld of `a` to `b` by the weld's own call, as the welder's release runs it: a weld_C spawned on `a`, welded at `b`.
// The weld when it stands after the call. Game thread.
void* WeldBy(void* a, void* b);
// The weld on this peer of `a` to `b` (its weld_a and weld_b) with `a` attached to `b`, null for none. Game thread.
void* WeldBetween(void* a, void* b);
// Whether the strut `gst` is tied to `a` and `b` on this peer, its own `attach` having set its two components to
// their roots.
bool StrutTied(void* gst, void* a, void* b);
// The glue points on this peer stuck to `prop`. Game thread.
int PointsOn(void* prop);
// The bottle held still with its nozzle inside `block`, its body out of every collision, so its own tick glues `block`.
bool PlaceBottle(void* bottle, void* block);
// The block held still on the nozzle of `bottle` (the one in the player's hand), its body out of collisions but its
// traces, so the bottle's own tick glues it. Game thread.
bool BlockOnNozzle(void* block, void* bottle);
// A strut between `a` and `b`, made as the strut maker's release makes one (its fields set, then its `attach`). Game thread.
void* StrutBy(void* a, void* b);

// The markers. Send: a client's to the host, the host's to every client (or one slot). Since: how many arrived.
bool SendMark(uint32_t token, int slot = -1);
uint32_t MarksNow();
// Waits for the other side's marker `token` after `since` markers, unless the run ended first. False then, and on a bound,
// which says INVALID.
bool AwaitMark(const char* tag, uint32_t token, uint32_t since, int seconds);
// HOST: every client's queued asks judged.
bool AwaitDrained(const char* tag);

// The run decided: the verdict, and the word that ends the other peers' waits.
void Decide(const char* tag, coop::rig_verdict::Outcome o, const char* fmt, ...);
// The other peer's signal `name`, unless the run ended first. False then, and on a bound, which says INVALID.
bool Await(const char* tag, const char* name, int seconds, std::string& text);

// The prelude. HOST: the client's puppet stands near; `blocks` blocks (and a bottle) dropped and announced as `placed`;
// the copies seen. CLIENT: walks to the host, takes the fixture and waits for its copies. False ends the run.
bool HostStart(const char* tag, Fixture& f, int blocks, bool bottle);
bool ClientStart(const char* tag, Fixture& f);

void RunHost(Arm arm);
void RunClient(Arm arm);
void RunJoiner();   // client 2 in the join arm

}  // namespace harness::autotest::joint_drill
