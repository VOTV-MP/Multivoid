// harness/autotest/autotest_wire_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the wire drill's
// files share. autotest_wire_drill.cpp holds the helpers, the prelude and the thread; autotest_wire_drill_host.cpp the
// host's fixture and judgements; autotest_wire_drill_client.cpp the clients' verbs and reads. Game thread for every read
// of the engine; the runners are on the drill's own thread.
//
// Every verdict is decided by an event: a client's marker sent behind its own ask on the one ordered stream lands after
// the ask, so the host judges once its queues are empty; a host's marker sent behind its own words lands after them, so a
// client reads its copies there. A bound passing says INVALID.

#pragma once

#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace harness::autotest::wire_drill {

enum class Arm : uint8_t { Off, Draw, Cut, Spark, Button, Switch, Join, Forged };
Arm CurrentArm();
const char* TagOf(Arm a);   // "wire-<arm>"

inline constexpr int kStepSec = 120;
inline constexpr int kWalkSec = 300;
inline constexpr int kJoinSec = 900;         // client 2 joins after slot 1's window and loads the world
inline constexpr float kAheadCm = 220.f;     // the fixture stands this far in front of the host
inline constexpr float kApartCm = 90.f;      // its props this far apart
inline constexpr float kReachCm = 150.f;     // a client's walk ends this near a prop
inline constexpr float kAwayCm = 2000.f;     // the forged arm's client walks to a navmesh point this far from the switch
inline constexpr float kStopSlackCm = 300.f;
inline constexpr float kMinAwayCm = 1500.f;  // past the judge's reach 200, the switch's bounds and the pose pad 600

// The markers' tokens (drill_marker Tag::kWire): a client's, sent behind its ask; the host's, behind its words.
inline constexpr uint32_t kDrawn = 1, kCut = 2, kSparked = 3, kHeld = 4, kLetGo = 5, kPressed = 6, kFlipped = 7, kForged = 8;
inline constexpr uint32_t kLit = 11, kCutDone = 12, kSparkRun = 13, kHeldLit = 14, kDark = 15, kPressLit = 16, kFlipDone = 17,
                          kJoined = 18;

// The fixture's props by element id (0 for one the arm does not drop): the host's `placed` text.
struct Fixture {
    uint32_t battery = 0, bulb = 0, button = 0, sw = 0;
};
std::string FixtureText(const Fixture& f);
bool ParseFixture(const std::string& t, Fixture& f);

inline constexpr const wchar_t* kBattery = L"prop_wirebattery_C";
inline constexpr const wchar_t* kBulb = L"prop_wireComponent_bulb_C";
inline constexpr const wchar_t* kButton = L"prop_wireComponent_button_C";
inline constexpr const wchar_t* kSwitch = L"prop_wireComponent_switch_C";

void* PropOf(uint32_t eid);
float Dist3(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
// A wire drawn between two actors' roots by the wire tool's own calls (attach_a, attach_b, the local player's), which the
// lane's watches see as the player's draw. The wire when it stands after them. Game thread.
void* DrawWire(void* a, void* b);
// The wire on this peer from `a` to `b` (its actor_a and actor_b), null for none. Game thread.
void* WireBetween(void* a, void* b);
// The prop's own action menu verb, as the use key ends it, by the local player. Game thread.
bool Action(void* prop, uint8_t action);
// The switch's `active` here; -1 when it does not read. Game thread.
int Active(void* sw);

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

// The prelude. HOST: the client's puppet stands near; the arm's props dropped and announced as `placed`; the copies seen.
// CLIENT: walks to the host, takes the fixture and waits for its copies. False ends the run (a verdict is said).
bool HostStart(const char* tag, Fixture& f, bool battery, bool bulb, bool button, bool sw);
bool ClientStart(const char* tag, Fixture& f);

void RunHost(Arm arm);
void RunClient(Arm arm);
void RunJoiner();   // client 2 in the join arm

}  // namespace harness::autotest::wire_drill
