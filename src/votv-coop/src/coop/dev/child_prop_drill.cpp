// coop/dev/child_prop_drill.cpp -- see coop/dev/child_prop_drill.h.
//
// The host judges and every reading comes to it over the drill chat. A break crosses on the same ordered lane as the chat
// line the host says after it, so a client that holds the host's word has applied the break: a door still standing then is
// a FAIL said at once. Only the loose door, a birth on its own path, is waited for, and a wait ends in INVALID. Each word
// carries the host's count of hung and loose doors. Nothing here reads a clock to judge.

#include "coop/dev/child_prop_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/child_prop_break.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::child_prop_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace DR = coop::director;
namespace RV = coop::rig_verdict;
namespace CP = coop::child_prop_break;
using ue_wrap::FVector;

constexpr const char* kVerdict = "child_prop";
constexpr const char* kHead    = "[CHILD-DRILL] ";
constexpr const wchar_t* kDoor = L"prop_bunkhouseDoor_C";
constexpr int kMaxSwings       = 40;       // a crowbar deals 10 a swing
constexpr int kMaxBurns        = 2000;     // fireDamage calls, one a tick
constexpr float kBurnDamage    = 10.f;     // each call's
constexpr int kReadEvery       = 15;       // a waiting reading walks the object list every this many ticks
constexpr float kSwingFromCm   = 130.f;    // a swing at a door is made from this near its middle
constexpr float kEyeUpCm       = 60.f;     // the eye above the body's middle
constexpr float kStandReachCm  = 60.f;     // this near the swinging spot, the walker is there
constexpr int kWalkMaxS        = 200;      // the walk's bound; past it, INVALID
constexpr uint64_t kSwingMs    = 1500;     // the swing's own animation and recovery
constexpr uint64_t kBoundMs    = 280000;   // any of the host's waits (a join is the longest); past it, INVALID

enum class Arm : uint8_t { Off, Run, Fire, Alone };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::child_prop_drill);
        if (v == "run") return Arm::Run;
        if (v == "fire") return Arm::Fire;
        if (v == "alone") return Arm::Alone;
        return Arm::Off;
    }();
    return arm;
}

// The rejoined client is a second process of the run: the rig sets the variable for it alone.
bool Rejoined() {
    static const bool r = coop::config::ReadEnv("VOTVCOOP_CHILD_PROP_DRILL_REJOIN") == "1";
    return r;
}

// HOST: Arm, (fire: Burn,) Live, then run: Eye, Far, Join, Swing, Both; alone: Leave, Rejoin.
// CLIENT: slot 1 run: Arm, Live, Far, Walk, Swing, Both; fire: Arm, Live; alone: Arm, Live, Leave. Slot 2: Arm, Join, Both.
// The rejoiner: Arm, Join.
enum class Step : uint8_t { Arm, Burn, Live, Eye, Far, Join, Walk, Swing, Both, Leave, Rejoin, Done };
Step g_step = Step::Arm;
bool g_isHost = false;
uint64_t g_stepMs = 0;
uint64_t g_swingMs = 0;     // CLIENT: the next swing
int g_swings = 0;
int g_burns = 0;            // HOST: the fire calls made
int g_polls = 0;
bool g_joinSaid = false;    // HOST: the word for the joiner or rejoiner is said
bool g_got1 = false, g_got2 = false;   // HOST, Both: each client's reading taken
uint32_t g_refused0 = 0;    // HOST: the refusals before the far swing
int g_hung = 0;             // the host's count of hung doors, as its last word said it
int g_loose = 0;            // and of loose ones
std::string g_said;         // HOST: the legs' readings
std::string g_a, g_b;       // the two doors' names, the same on every peer
ue_wrap::CachedObjRef g_burning;       // HOST, Burn: door A
std::shared_ptr<DR::BackgroundWalk> g_walk;   // CLIENT: the walk to the second door

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

std::string NameOf(void* o) {
    const std::wstring w = R::ToString(R::NameOf(o));
    return std::string(w.begin(), w.end());
}

// The hung doors in this world, by name; the class's template stands at the origin.
std::vector<std::string> Doors() {
    std::vector<std::string> out;
    for (void* o : R::FindObjectsByClass(kDoor)) {
        FVector p{};
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__") && E::TryGetActorLocation(o, p) &&
            std::fabs(p.X) + std::fabs(p.Y) > 1000.f)
            out.push_back(NameOf(o));
    }
    std::sort(out.begin(), out.end());
    return out;
}
void* Door(const std::string& name) {
    for (void* o : R::FindObjectsByClass(kDoor))
        if (o && R::IsLive(o) && NameOf(o) == name) return o;
    return nullptr;
}

// The loose doors in this world: what a break makes, a plain prop_C of the row bh_door.
int Loose() {
    int n = 0;
    for (void* o : R::FindObjectsByClass(L"prop_C"))
        if (o && R::IsLive(o) && R::ClassNameOf(o) == L"prop_C" && ue_wrap::prop::GetPropNameString(o) == L"bh_door") ++n;
    return n;
}

// The middle of the door's own mesh. The actor's box is no aim: it holds the swinger's arrows too, which carry its middle
// off the leaf, and a line from the near side then ends before the door.
bool Centre(void* door, FVector& at) {
    void* const mesh = ue_wrap::prop::GetStaticMesh(door);
    FVector ext{};
    return mesh && E::TryGetComponentBounds(mesh, at, ext);
}

// `body` can swing at `door` from where it stands: near its middle, with the door the first thing on the way there.
bool InSwing(void* body, void* door) {
    FVector eye{}, mid{};
    if (!door || !Centre(door, mid) || !E::TryGetActorLocation(body, eye)) return false;
    eye.Z += kEyeUpCm;
    if (std::hypot(mid.X - eye.X, mid.Y - eye.Y) > kSwingFromCm) return false;
    ue_wrap::trace::Hit hit{};
    return ue_wrap::trace::LineHitChannel(body, eye, mid, 0, nullptr, 0, &hit) && hit.blocked && hit.actor == door;
}

// The spot to swing at `door` from: of 16 places kSwingFromCm off it that stand on a floor and whose line to the door's middle the
// swing's own channel finds clear, the one the NavMesh reaches from `body` by the shortest route. False when none.
bool SwingSpot(void* body, void* door, FVector& spot) {
    static const uint8_t kStatic[] = {0};
    FVector mid{}, at{};
    if (!body || !Centre(door, mid) || !E::TryGetActorLocation(body, at)) return false;
    float best = -1.f;
    for (int i = 0; i < 16; ++i) {
        const float a = static_cast<float>(i) * 0.3926991f;
        const FVector eye{mid.X + kSwingFromCm * std::cos(a), mid.Y + kSwingFromCm * std::sin(a), mid.Z + 30.f};
        ue_wrap::trace::Hit hit{}, floor{};
        if (!ue_wrap::trace::LineHitChannel(body, eye, mid, 0, nullptr, 0, &hit) || !hit.blocked || hit.actor != door) continue;
        if (!ue_wrap::trace::LineHitForObjects(body, eye, FVector{eye.X, eye.Y, eye.Z - 300.f}, kStatic, 1, nullptr, 0, &floor) ||
            !floor.blocked)
            continue;
        float len = 0.f;
        if (!DR::RouteInLegs(body, at, floor.point, kStandReachCm, &len) || (best >= 0.f && len >= best)) continue;
        best = len;
        spot = floor.point;
    }
    return best >= 0.f;
}

// HOST: a lethal hit's own entry: addDamage hands it to the door's physics impact, which runs `broken` and destroys it.
// True when the door went and left its loose one; else the run has ended.
bool BreakByHit(const std::string& name) {
    void* const door = Door(name);
    const int before = Loose();
    ue_wrap::ParamFrame f(door ? R::FindDispatchFunctionCached(R::ClassOf(door), L"addDamage") : nullptr);
    if (!door || !f.valid() || !f.Set<float>(L"damage", 100000.f) || !ue_wrap::Call(door, f) || Door(name)) {
        HostEnds(RV::Outcome::Invalid, g_said + "the host could not break " + name);
        return false;
    }
    UE_LOGI("%shost: broke %s, loose doors %d -> %d", kHead, name.c_str(), before, Loose());
    if (Loose() != before + 1) {
        HostEnds(RV::Outcome::Invalid, g_said + "the host's break made no loose door");
        return false;
    }
    return true;
}

// A prop's physics impact component, or null.
void* PhysicsImpactOf(void* prop) {
    static int32_t off = -2;
    if (off == -2) {
        void* const cls = R::FindClass(L"prop_C");
        if (!cls) return nullptr;
        off = R::FindPropertyOffset(cls, L"physicsImpact");
    }
    if (off < 0) return nullptr;
    void* const comp = *reinterpret_cast<void**>(static_cast<uint8_t*>(prop) + off);
    return comp && R::IsLive(comp) ? comp : nullptr;
}

// HOST: says `word` with the two doors' names and the counts of hung and loose doors as they stand now.
void SayWord(const char* word) {
    g_hung = static_cast<int>(Doors().size());
    g_loose = Loose();
    DC::Say(W(word) + g_a + " " + g_b + " " + std::to_string(g_hung) + " " + std::to_string(g_loose));
}

// HOST: one fireDamage a tick on door A's physics impact, as a fire does, until it takes the door.
void Burn() {
    if (!g_burning.Alive()) {
        if (!g_burns) return HostEnds(RV::Outcome::Invalid, "door " + g_a + " was not there to burn");
        UE_LOGI("%shost: burnt %s with %d fire calls, loose doors %d -> %d", kHead, g_a.c_str(), g_burns, g_loose, Loose());
        if (Loose() != g_loose + 1) return HostEnds(RV::Outcome::Invalid, "the burnt door made no loose door");
        SayWord("host broke ");
        Next(Step::Live);
        return;
    }
    void* const comp = PhysicsImpactOf(g_burning.Get());
    ue_wrap::ParamFrame f(comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"fireDamage") : nullptr);
    if (!comp || !f.valid() || !f.Set<float>(L"damage", kBurnDamage) || !ue_wrap::Call(comp, f))
        return HostEnds(RV::Outcome::Invalid, "fireDamage could not be called on " + g_a);
    if (++g_burns >= kMaxBurns && g_burning.Alive())
        return HostEnds(RV::Outcome::Invalid, g_a + " still stands after " + std::to_string(g_burns) + " fire calls");
}

// HOST: `line`'s reading "<broken doors still standing> <loose doors>" of the player `leg`. False until the line is in, and
// once it has ended the run: a door standing, or a reading that does not parse.
bool Judge(const char* line, const char* leg) {
    std::string rest;
    if (!DC::SeenRestOf(W(line), &rest)) return false;
    int stands = -1, n = -1;
    if (std::sscanf(rest.c_str(), "%d %d", &stands, &n) != 2) {
        HostEnds(RV::Outcome::Invalid, g_said + leg + " said '" + rest + "'");
        return false;
    }
    const bool ok = stands == 0 && n == g_loose;
    g_said += std::string(leg) + ": " + std::to_string(stands) + " broken door(s) standing, loose " + std::to_string(n) + "/" +
              std::to_string(g_loose) + (ok ? "; " : " WRONG; ");
    if (!ok) {
        HostEnds(RV::Outcome::Fail, g_said);
        return false;
    }
    return true;
}

void HostTick(coop::net::Session* s) {
    if (InStep() > kBoundMs)
        return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (CurrentArm() == Arm::Run && s->IsSlotWorldReady(2))
            return HostEnds(RV::Outcome::Invalid, "slot 2 was in before the first break");
        const std::vector<std::string> doors = Doors();
        if (doors.size() < 2) return HostEnds(RV::Outcome::Invalid, "fewer than two bunkhouse doors in this world");
        g_a = doors[0];
        g_b = doors[1];
        if (CurrentArm() == Arm::Fire) {
            g_loose = Loose();
            g_burning.Set(Door(g_a));
            Next(Step::Burn);
            return;
        }
        if (!BreakByHit(g_a)) return;
        SayWord("host broke ");
        Next(Step::Live);
        return;
    }
    case Step::Burn:
        Burn();
        return;
    case Step::Live:
        if (!Judge("c1 live=", "A slot 1")) return;
        if (CurrentArm() == Arm::Fire) return HostEnds(RV::Outcome::Pass, g_said);
        if (CurrentArm() == Arm::Alone) {
            DC::Say(W("host leave"));
            Next(Step::Leave);
            return;
        }
        Next(Step::Eye);
        return;
    case Step::Eye: {
        // A swing is judged by the eye the sender's puppet holds as it arrives. A joiner is world-ready before his first
        // pose, and a swing asked then is refused for "no eye", which says nothing of the reach.
        coop::RemotePlayer& guest = coop::puppet_drive::Puppet(1);
        ue_wrap::FVector eye{};
        if (!guest.valid() || !guest.HasPose() || !guest.TryGetEyePosition(eye)) return;
        g_refused0 = CP::DevRefused();
        DC::Say(W("host far"));
        Next(Step::Far);
        return;
    }
    case Step::Far: {
        std::string rest;
        if (!DC::SeenRestOf(W("c1 far="), &rest)) return;
        if (rest != "1") return HostEnds(RV::Outcome::Fail, g_said + "far swing not asked WRONG");
        if (CP::DevApplied() > 0 || !Door(g_b)) return HostEnds(RV::Outcome::Fail, g_said + "far swing taken WRONG");
        if (CP::DevRefused() == g_refused0) return;   // not served yet
        // A refusal for any other cause says nothing of the reach bound.
        if (std::strcmp(CP::DevLastRefusal(), "out of reach") != 0)
            return HostEnds(RV::Outcome::Invalid,
                            g_said + "far swing refused for '" + CP::DevLastRefusal() + "', not for reach");
        g_said += "far swing refused out of reach; ";
        Next(Step::Join);
        return;
    }
    case Step::Join:
        if (!g_joinSaid) {
            if (!s->IsSlotWorldReady(2) || !DC::SeenHas(W("c2 ready"))) return;
            SayWord("host joined ");
            g_joinSaid = true;
        }
        if (!Judge("c2 join=", "A slot 2")) return;
        DC::Say(W("host walk"));
        Next(Step::Swing);
        return;
    case Step::Swing: {
        if (DC::SeenHas(W("c1 walk=0"))) return HostEnds(RV::Outcome::Invalid, g_said + "slot 1 could not walk to " + g_b);
        std::string rest;
        if (!DC::SeenRestOf(W("c1 swung="), &rest)) return;
        if (Door(g_b)) return HostEnds(RV::Outcome::Fail, g_said + "B host stands after " + rest + " swings WRONG");
        if (!CP::DevApplied()) return HostEnds(RV::Outcome::Invalid, g_said + "B went with no asked swing landed");
        g_said += "B host gone after " + rest + " swings (" + std::to_string(CP::DevApplied()) + " landed); ";
        g_hung = static_cast<int>(Doors().size());
        g_loose = Loose();
        DC::Say(W("host read ") + std::to_string(g_hung) + " " + std::to_string(g_loose));
        Next(Step::Both);
        return;
    }
    case Step::Both:
        if (!g_got1) g_got1 = Judge("c1 b=", "B slot 1");
        if (g_step == Step::Both && !g_got2) g_got2 = Judge("c2 b=", "B slot 2");
        if (g_step == Step::Both && g_got1 && g_got2) HostEnds(RV::Outcome::Pass, g_said);
        return;
    case Step::Leave:
        if (s->connected()) return;
        UE_LOGI("%shost: alone, breaks %s", kHead, g_b.c_str());
        if (coop::config::ResolveFlag(::coop::config_registry::rows::child_prop_alone_wipe)) CP::DevForget();
        if (!BreakByHit(g_b)) return;
        Next(Step::Rejoin);
        return;
    case Step::Rejoin:
        if (!g_joinSaid) {
            if (!DC::SeenHas(W("c1r ready"))) return;
            SayWord("host joined ");
            g_joinSaid = true;
        }
        if (!Judge("c1r join=", "A and B rejoiner")) return;
        HostEnds(RV::Outcome::Pass, g_said);
        return;
    default:
        return;
    }
}

// The doors' names and the counts off the host's last `word`. False until one is in.
bool TakeWord(const char* word) {
    std::string rest;
    if (!DC::SeenRestOf(W(word), &rest)) return false;
    const size_t a = rest.find(' ');
    const size_t b = a == std::string::npos ? a : rest.find(' ', a + 1);
    if (b == std::string::npos) return false;
    g_a = rest.substr(0, a);
    g_b = rest.substr(a + 1, b - a - 1);
    return std::sscanf(rest.c_str() + b + 1, "%d %d", &g_hung, &g_loose) == 2;
}

// CLIENT: says `line` with how many of the broken `doors` still stand here and the loose count. At once when one stands (the
// host's word came after the break on the same ordered lane, so nothing more takes it down), else when the loose doors reach
// the host's count. A door counts as standing by its name, or by more hung doors here than the host has. True once said.
bool SayReading(const char* line, const std::vector<std::string>& doors) {
    if (g_polls++ % kReadEvery) return false;
    int stands = 0;
    std::string named;
    for (const std::string& d : doors)
        if (Door(d)) {
            ++stands;
            named += " " + d;
        }
    const int hung = static_cast<int>(Doors().size());
    stands = (std::max)(stands, hung - g_hung);   // parenthesised: windows.h has a `max` macro
    const int n = Loose();
    if (!stands && n != g_loose) return false;
    UE_LOGI("%sclient: %s standing%s, hung %d/%d, loose %d/%d", kHead, line, stands ? named.c_str() : " none", hung, g_hung, n,
            g_loose);
    DC::Say(W(line) + std::to_string(stands) + " " + std::to_string(n));
    return true;
}

// CLIENT: the director walks to the swinging spot by door B; false when there is none. The walk empties the hand.
bool StartWalk(void* body) {
    void* const door = Door(g_b);
    FVector spot{};
    if (!door || !SwingSpot(body, door, spot)) return false;
    UE_LOGI("%sclient: walks to (%.0f, %.0f, %.0f) by %s", kHead, spot.X, spot.Y, spot.Z, g_b.c_str());
    g_walk = DR::StartBackgroundWalk(spot, kStandReachCm, kWalkMaxS, /*carry=*/false, door);
    return true;
}

void Swing(void* body) {
    void* const door = Door(g_b);
    void* const pc = E::GetController(body);
    FVector eye{}, mid{};
    if (door && pc && E::TryGetActorLocation(body, eye) && Centre(door, mid)) {
        eye.Z += kEyeUpCm;
        const float dx = mid.X - eye.X, dy = mid.Y - eye.Y, dz = mid.Z - eye.Z;
        E::SetControlRotation(pc, ue_wrap::FRotator{std::atan2(dz, std::hypot(dx, dy)) * 57.29578f,
                                                    std::atan2(dy, dx) * 57.29578f, 0.f});
    }
    if (::GetTickCount64() < g_swingMs) return;
    if (!door || g_swings >= kMaxSwings) {
        DC::Say(W("c1 swung=") + std::to_string(g_swings));
        Next(Step::Both);
        return;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(body), L"attack"));
    const bool ran = f.valid() && ue_wrap::Call(body, f);
    ++g_swings;
    g_swingMs = ::GetTickCount64() + kSwingMs;
    UE_LOGI("%sclient: swing %d (ran=%d)", kHead, g_swings, ran ? 1 : 0);
}

void ClientTick(uint8_t me) {
    void* const body = coop::players::Registry::Get().Local();
    if (!body) return;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (Rejoined()) {
            DC::Say(W("c1r ready"));
            Next(Step::Join);
        } else if (me == 1) {
            if (CurrentArm() == Arm::Run) coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", L"prop_crowbar_C");
            DC::Say(W("c1 ready"));
            Next(Step::Live);
        } else {
            if (me == 2) DC::Say(W("c2 ready"));
            Next(me == 2 ? Step::Join : Step::Done);
        }
        return;
    case Step::Live:
        if (!TakeWord("host broke ") || !SayReading("c1 live=", {g_a})) return;
        Next(CurrentArm() == Arm::Run ? Step::Far : CurrentArm() == Arm::Alone ? Step::Leave : Step::Done);
        return;
    case Step::Leave:
        if (!DC::SeenHas(W("host leave"))) return;
        UE_LOGI("%sclient: LIFE1 DONE", kHead);   // the rig's --rejoin-marker
        Next(Step::Done);
        return;
    case Step::Far: {
        if (!DC::SeenHas(W("host far"))) return;
        void* const b = Door(g_b);
        FVector mid{};
        const bool asked = b && Centre(b, mid) && CP::AskHit(b, 100000.f, mid);
        DC::Say(W("c1 far=") + (asked ? "1" : "0"));
        Next(Step::Walk);
        return;
    }
    case Step::Join: {
        if (!TakeWord("host joined ")) return;
        const bool lone = Rejoined();
        if (!SayReading(lone ? "c1r join=" : "c2 join=", lone ? std::vector<std::string>{g_a, g_b} : std::vector<std::string>{g_a}))
            return;
        Next(lone ? Step::Done : Step::Both);
        return;
    }
    case Step::Walk: {
        if (!g_walk) {
            if (!DC::SeenHas(W("host walk"))) return;
            if (StartWalk(body)) return;
        } else if (!g_walk->state.load()) {
            // The spot may lie behind the door, which the NavMesh does not know: the walk ends where the door is in reach.
            if (InSwing(body, Door(g_b))) DR::CancelBackgroundWalk(*g_walk);
            return;
        } else if (InSwing(body, Door(g_b))) {
            coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", L"prop_crowbar_C");
            g_swingMs = ::GetTickCount64() + kSwingMs;   // one swing's length to look before the first
            Next(Step::Swing);
            return;
        }
        DC::Say(W("c1 walk=0"));
        Next(Step::Done);
        return;
    }
    case Step::Swing:
        Swing(body);
        return;
    case Step::Both: {
        std::string rest;
        if (!DC::SeenRestOf(W("host read "), &rest) || std::sscanf(rest.c_str(), "%d %d", &g_hung, &g_loose) != 2) return;
        if (!SayReading(me == 1 ? "c1 b=" : "c2 b=", {g_b})) return;
        Next(Step::Done);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (CurrentArm() == Arm::Off || !s || !s->running() || g_step == Step::Done) return;
    const bool host = s->role() == coop::net::Role::Host;
    // The alone arm's host goes on with no peer; every other wait starts with one.
    if (!s->connected() && !(host && (g_step == Step::Leave || g_step == Step::Rejoin))) return;
    g_isHost = host;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (CurrentArm() == Arm::Off) return;
    if (CurrentArm() == Arm::Alone && g_isHost) return;   // its client leaving is a leg of the arm
    if (g_walk) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_burning.Reset();
    Next(Step::Arm);
    g_stepMs = 0;
    g_swingMs = 0;
    g_swings = g_burns = g_polls = 0;
    g_joinSaid = g_got1 = g_got2 = false;
    g_said.clear();
    g_a.clear();
    g_b.clear();
}

}  // namespace coop::dev::child_prop_drill
