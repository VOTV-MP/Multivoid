// harness/autotest/autotest_wire_parts_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the wire
// parts drill's files share. autotest_wire_parts_drill.cpp holds the helpers, the prelude and the thread;
// autotest_wire_parts_drill_host.cpp the host's fixture and judgements; autotest_wire_parts_drill_client.cpp the clients'
// reads and walk. The markers, the verdict and the wire draw are the wire drill's (autotest_wire_drill_detail.h).
//
// Every verdict is decided by an event: the host's marker, sent behind its own words, lands after them, so a client reads
// its copies there, and a client's read waits for its own lane's ticks (the replay runs once a tick), never a clock. A
// bound passing says INVALID.

#pragma once

#include "autotest_wire_drill_detail.h"

#include <cstdint>
#include <string>

namespace harness::autotest::wire_parts_drill {

enum class Arm : uint8_t { Off, Parts, Gun, Beam, Join };
Arm CurrentArm();
const char* TagOf(Arm a);   // "wire-parts-<arm>"

using wire_drill::kStepSec;
using wire_drill::kWalkSec;
using wire_drill::kJoinSec;
inline constexpr float kAheadCm = 250.f;     // the fixture stands this far in front of the host
inline constexpr float kApartCm = 100.f;     // its props this far apart
inline constexpr float kFarBeamCm = 500.f;   // the far beam at least this far from the first
inline constexpr float kOnBeamCm = 40.f;     // the client's walk ends this near the first beam's place
inline constexpr float kArrivedCm = 350.f;   // a body this near the far beam was sent there
inline constexpr float kSlidAlpha = 0.9f;    // a piston's `alpha` past this has slid out

// The host's markers (drill_marker Tag::kWire), each behind its own words.
inline constexpr uint32_t kPowered = 21, kShotSent = 22, kTpDone = 23, kJoined = 24;

// The fixture's props by element id (0 for one the arm does not drop): the host's `placed` text.
struct Fixture {
    uint32_t battery = 0, piston = 0, motor = 0, gun = 0, beamA = 0, beamB = 0;
};
std::string FixtureText(const Fixture& f);
bool ParseFixture(const std::string& t, Fixture& f);

inline constexpr const wchar_t* kBattery = L"prop_wirebattery_C";
inline constexpr const wchar_t* kPiston = L"prop_wireComponent_piston_C";
inline constexpr const wchar_t* kMotor = L"prop_wireComponent_axis_C";
inline constexpr const wchar_t* kGun = L"prop_wireComponent_rozgun_C";
inline constexpr const wchar_t* kBeam = L"prop_wireComponent_tpBeam_C";
inline constexpr const wchar_t* kShots[] = {L"arirGun_shoot_C", L"tentacleBallShot_C", L"kavotiaShot_C"};

// A part's own fields here: a bool (`active`) as 0 or 1, a float (`alpha`); -1 when it does not read. Game thread.
int BoolField(void* o, const wchar_t* name);
float FloatField(void* o, const wchar_t* name);
// The wire gun's shots alive on this peer. Game thread.
int ShotsHere();
// Waits for `n` more of this peer's wire lane ticks (the client's replay runs once a tick). False on a bound (INVALID).
bool AwaitTicks(const char* tag, uint32_t n);

// The prelude. HOST: the client's puppet stands near; the arm's props dropped and announced as `placed`; the copies seen.
// CLIENT: walks to the host, takes the fixture and waits for its copies. False ends the run (a verdict is said).
bool HostStart(const char* tag, Fixture& f);
bool ClientStart(const char* tag, Fixture& f);
// Which props an arm drops.
Fixture Wanted(Arm a);

void RunHost(Arm arm);
void RunClient(Arm arm);
void RunJoiner();   // client 2 in the join arm

}  // namespace harness::autotest::wire_parts_drill
