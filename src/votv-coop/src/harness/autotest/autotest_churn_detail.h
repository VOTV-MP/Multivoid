// harness/autotest/autotest_churn_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the butter churn drill's
// files share (the churn is coop/props/prop_act_churn: two families of prop_act). autotest_churn.cpp holds the helpers, the shared prelude and the churn, take, return and race arms;
// autotest_churn_pour.cpp the pour, nohand and far arms. Game thread for every read of the engine; the runners are on the
// drill's own thread.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>
#include <string>

namespace harness::autotest::churn_drill {

inline constexpr const char* kTagChurn = "churn";
inline constexpr const char* kTagTake = "churn-take";
inline constexpr const char* kTagReturn = "churn-return";
inline constexpr const char* kTagRace = "churn-race";
inline constexpr const char* kTagPour = "churn-pour";
inline constexpr const char* kTagNoHand = "churn-nohand";
inline constexpr const char* kTagFar = "churn-far";

inline constexpr int kStepSec = 120;
inline constexpr int kWalkSec = 300;          // the director's own deadline bounds a walk; the wait for its end is longer
inline constexpr float kReachCm = 150.f;      // the client's walk ends this near the churn
inline constexpr float kAheadCm = 250.f;      // the churn stands this far in front of the host
inline constexpr float kAwayCm = 2000.f;      // the far arm's client walks to a navmesh point this far from the churn
inline constexpr float kStopSlackCm = 300.f;  // a walk may stop this far short of its goal
inline constexpr float kMinAwayCm = 1500.f;   // and must end at least this far: past the judge's reach 200, the churn's radius, pose pad 600
inline constexpr float kSeedMilk = 0.05f;     // the milk a seeded churn holds: a press or two turns it to butter at once
inline constexpr uint32_t kMarkChurn = 1, kMarkTake = 2;  // the tokens of the drill's markers
inline constexpr uint16_t kForgedId = 0x7C01, kForgedId2 = 0x7C02;  // the ids of the requests and the commit the client forges
inline constexpr uint8_t kOpPour = 1, kOpTake = 2;  // the pour and take family's ops, in a request's verb[0]

// A churn's own fields as they read here.
struct Churn {
    bool ok = false;
    bool butter = false;
    float milk = 0.f;
    float speed = 0.f;
};

void* ChurnOf(uint32_t eid);   // the live prop an element id names
Churn ReadChurn(void* churn);
bool PressAction(void* churn, uint8_t action);   // the churn's own verb on a copy, as the use key ends it
bool PressUsedOn(void* churn);                   // its playerUsedOn with the local player, as a pour is made
int ButterInInventory();                         // the local inventory's records named butter; -1 when it cannot be read
int ButterPropsInWorld();                        // the world's props named butter (prop_food_C and prop_C)

// CLIENT: a PropActRequest of the churn's crank family (op 1), or of its pour and take family (op `op`), as no press of the game
// would send it, and a PropActCommit no grant asked for. Their replies match no pending ask, so the stale-reply seam holds them.
bool ForgeCrank(uint32_t eid, uint16_t id);
bool ForgeAsk(uint32_t eid, uint8_t op, uint16_t id);
bool ForgeCommit(uint32_t eid, uint16_t id, uint8_t committed);

// The run decided: the verdict, and the word that ends the other peer's waits.
void Decide(const char* tag, coop::rig_verdict::Outcome o, const char* fmt, ...);
// The other peer's signal `name`, unless the run ended first. False then, and on a bound, which says INVALID for both.
bool Await(const char* tag, const char* name, int seconds, std::string& text);

// The two halves of a run's start. HOST: the client's puppet stands, a churn is dropped in front of the host and announced
// as `placed`; the client's copy is `copy`. CLIENT: walks to the host, takes the churn's eid and its copy, and, when
// `walkTo`, to the churn. False ends the run (a verdict is said).
bool HostStart(const char* tag, uint32_t& eid);
bool ClientStart(const char* tag, bool walkTo, uint32_t& eid);

// The cranking leg the arms that need butter share. HOST: seeds its churn with a little milk, waits for the client's press of
// its crank, and waits for its own churn to turn the milk to butter. CLIENT: waits for the seed's state, presses its crank
// once through the churn's own verb, and says what the gate did with it (the press must be asked once and run nowhere).
// False ends the run.
bool HostCrankLeg(const char* tag, uint32_t eid);
bool ClientCrankLeg(const char* tag, uint32_t eid);

void RunChurnHost();   // churn
void RunChurnClient();
void RunTakeHost();    // take, return
void RunTakeClient();
void RunRaceHost();    // race
void RunRaceClient();
void RunPourHost();    // pour
void RunPourClient();
void RunNoHandHost();  // nohand
void RunNoHandClient();
void RunFarHost();     // far
void RunFarClient();

}  // namespace harness::autotest::churn_drill
