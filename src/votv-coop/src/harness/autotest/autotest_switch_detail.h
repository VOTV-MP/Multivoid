// harness/autotest/autotest_switch_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the switch drill's files
// share. autotest_switch.cpp holds the cast, the helpers, the press arm and the thread; autotest_switch_join.cpp the join arm
// and the refuse arm; autotest_switch_smoke.cpp the smoke arm. Game thread for every read of the engine; the runners are on the drill's own thread.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace harness::autotest::switch_drill {

inline constexpr const char* kTag = "switch";
inline constexpr const char* kTagRefuse = "switch-refuse";
inline constexpr const char* kTagRemote = "switch-remote";
inline constexpr const char* kTagRemoteOther = "switch-remote-other";
// The refuse arm's walk as it stands, or with a TV remote in the client's hand, linked to the asked lamp or to another one.
enum class Remote : uint8_t { No, Linked, Other };
inline constexpr const char* kTagRecord = "switch-record";
inline constexpr const char* kTagJoin = "switch-join";
inline constexpr const char* kTagSmoke = "switch-smoke";
inline constexpr const char* kTagToggle = "switch-toggle";
inline constexpr const char* kTagLevel = "switch-level";
inline constexpr const char* kTagBind = "switch-bindquiet";
inline constexpr const char* kTagOilLamp = "switch-oillamp";
inline constexpr const char* kTagLamps = "switch-lamps";  // the oil lamp and both remote arms in one game
inline constexpr int kStepSec = 120;
inline constexpr int kWalkSec = 300;       // the director's own deadline bounds a walk; the wait for its end is longer
inline constexpr float kReachCm = 150.f;   // the client's walk ends this near a prop
inline constexpr float kAheadCm = 250.f;   // the row stands this far in front of the host, its props this far apart
inline constexpr float kApartCm = 160.f;
inline constexpr float kAwayCm = 2000.f;   // the refuse arm's client walks to a navmesh point this far from the lamp
inline constexpr float kStopSlackCm = 300.f;  // a walk may stop this far short of its goal (kReachCm and the route's own slack)
inline constexpr float kMinAwayCm = 1500.f; // and must end at least this far: past the judge's reach 200, the lamp's radius, pose pad 600

// The cast: the props the host drops, in the order of the row, and what each is called in a verdict. `tripod`: the prop is
// the spotlight's tripod, whose switch is its child head's.
struct Cast {
    const wchar_t* cls;
    const char* name;
    const wchar_t* field;  // the switch
    bool level;            // carries a heat level, its int `power`
    bool tripod;
    bool click;            // the game's own action plays `lightswitch` at it, so a press taken from another player clicks here
};
inline constexpr Cast kCast[] = {
    {L"prop_deskLamp_C", "desk lamp", L"active", false, false, false},
    {L"prop_floorlamp_C", "floor lamp", L"active", false, false, true},
    {L"prop_lightIntWall1_C", "wall light", L"active", false, false, true},
    {L"prop_spotlightHead_C", "spotlight head", L"active", false, false, true},
    {L"prop_cookingPad_C", "hot plate", L"active", true, false, false},
    {L"prop_beacon_C", "beacon", L"isActive", false, false, false},
    {L"prop_spotlight_C", "spotlight tripod", L"active", false, true, true},
    {L"prop_arirLamp_C", "arir lamp", L"opened", false, false, false},
};
inline constexpr size_t kCastCount = sizeof(kCast) / sizeof(kCast[0]);

// One press of the client's: the prop, the verb the use key ends in (an action menu's number, or the tripod head's "use"
// by name), and a name for the verdict.
struct Press {
    size_t prop;
    uint8_t action;
    bool use;
    const char* what;
};
inline constexpr Press kPresses[] = {
    {0, 5, false, "the desk lamp's switch"},
    {1, 4, false, "the floor lamp's switch"},
    {2, 4, false, "the wall light's switch"},
    {3, 4, false, "the spotlight head's switch"},
    {4, 8, false, "the hot plate's switch"},
    {4, 5, false, "the hot plate's heat level"},
    {5, 4, false, "the beacon's switch"},
    {6, 0, true, "the spotlight tripod's use"},
    {7, 4, false, "the arir lamp's switch"},
};
inline constexpr size_t kPressCount = sizeof(kPresses) / sizeof(kPresses[0]);
inline constexpr uint8_t kStepAction = 5;   // the hot plate's heat level step (its action 8 is its switch)

// A prop's switch and level as it reads here.
struct Sw {
    bool ok = false;
    bool on = false;
    int level = 0;
    bool operator==(const Sw& o) const { return ok == o.ok && on == o.on && level == o.level; }
};

// The host's counts of the asker's slot (1), the events the host's verdicts read: asks the host granted (its body ran and told the
// state, or it answered the asker with the state it holds), asks it refused (any reason), states it told every client or one asker, the clicks
// played here and the asks whose body ran and landed; `told` is the states told every client for the one element `ReadHost` was given
// (`changes` is every prop's, a lamp's birth included). Game thread.
struct HostCount {
    uint32_t granted = 0, refused = 0, changes = 0, told = 0, resent = 0, clicks = 0, ran = 0, unlanded = 0;
};
HostCount ReadHost(uint32_t eid = 0);

// CLIENT: a raw PropActRequest of the Switch family for element `eid`, asking it `on` and `level`, as no press made it (a forged ask); `id` is a
// request id no real ask holds, so the host's reply is the stale-reply seam's. False when the session refused it.
inline constexpr uint16_t kForgedId = 0x7F01, kForgedId2 = 0x7F02;
bool ForgeAsk(uint32_t eid, bool on, uint16_t id, uint8_t level = 0);

void* PropOf(uint32_t eid);                          // the live prop an element id names (the tripod, for the tripod's)
void* SwitchedOf(uint32_t eid, size_t cast);         // the prop whose switch it is (the tripod's head), or null
Sw ReadSw(void* obj, size_t cast);
bool PressAction(void* obj, const Press& press);     // the verb itself, on a copy
bool ForceSw(void* obj, size_t cast, bool on);       // the copy's own switch written and its upd run: no press
std::string SwText(const Sw& s);
bool ParseSw(const std::string& t, Sw& out);
std::vector<std::string> Words(const std::string& text);
std::string Sig(const char* base, size_t k);
std::string EidsText(const uint32_t (&eids)[kCastCount]);

// The run decided: the verdict, and the word that ends the other peer's waits.
void Decide(const char* tag, coop::rig_verdict::Outcome o, const char* fmt, ...);
// The other peer's signal `name`, unless the run ended first. False then, and on a bound, which says INVALID for both.
bool Await(const char* tag, const char* name, int seconds, std::string& text);

// HOST: the client's puppet stands here and has taken a pose.
bool ClientPuppetUp();
// HOST: the cast's prop `i` dropped on the floor `ahead` and `side` cm from the host, and its element id once enrolled.
bool DropAt(size_t i, float ahead, float side, uint32_t& eid);
// The same for a prop of class `className`, which the cast need not list (the smoke arm's detector).
bool DropClass(const wchar_t* className, float ahead, float side, uint32_t& eid);
bool DropAll(uint32_t (&eids)[kCastCount]);
// CLIENT or HOST: every prop of the cast has a copy here, the tripod's head made.
bool CopiesUp(const uint32_t (&eids)[kCastCount]);

void RunHost();          // press
void RunClient();
void RunRefuseHost(Remote remote = Remote::No);    // refuse, and the two remote arms
void RunRefuseClient(Remote remote = Remote::No);
void RunRecordHost();    // record
void RunRecordClient();
void RunJoinHost();      // join
void RunJoinClient();
void RunRejoin();
void RunSmokeHost();     // smoke
void RunSmokeClient();
void RunToggleHost();    // toggle, level and bindquiet: autotest_switch_arms.cpp
void RunToggleClient();
void RunLevelHost();
void RunLevelClient();
void RunBindHost();
void RunBindClient();
void RunOilLampHost();   // oillamp: autotest_switch_oillamp.cpp
void RunOilLampClient();

}  // namespace harness::autotest::switch_drill
