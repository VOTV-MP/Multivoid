// src/coop/dev/small_things_world.cpp -- small_things_drill's stages about the world round a prop: erieball, flicker, rope, hand,
// sounds and its clock.

#include "small_things_kit.h"

#include "coop/dev/drill_props.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/items/hook_anchor.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/shots/shot_counters.h"
#include "coop/world/sound_catalog.h"
#include "coop/world/spawn_authority.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/hook.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/lightswitch.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/daynightcycle.h"

#include <cmath>
#include <map>
#include <set>

namespace coop::dev::small_things {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace H  = ue_wrap::hook;
namespace IS = coop::interactable_sync;
namespace LS = ue_wrap::lightswitch;
namespace R  = ue_wrap::reflection;
namespace SH = coop::shots;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FRotator;
using ue_wrap::FVector;

int Exactly(const wchar_t* cls) {
    int n = 0;
    for (void* const o : Live(cls)) n += R::NameEquals(R::NameOf(R::ClassOf(o)), cls) ? 1 : 0;
    return n;
}

// ---- erieball: an evil Erie hold swung at nothing ----

constexpr const wchar_t* kIgnite = L"/Game/audio/effects/ignite.ignite";
constexpr const wchar_t* kBall   = L"fireball_mini_C";
std::set<uint32_t> g_balls;
std::map<void*, R::SlotId> g_ballSeen;
int g_ownBalls = 0;
SH::LaneCounters g_shots0;

void FromHere() {
    g_balls.clear();
    g_ballSeen.clear();
    g_ownBalls = 0;
    g_shots0 = SH::GetCounters();
    HearFrom();
}
bool HostListens(std::string&) { FromHere(); return true; }
bool TakeErie(std::string& why) {
    FromHere();
    return TakeInHand(L"prop_erieHold_evil_C", L"/Game/objects/prop_erieHold_evil.prop_erieHold_evil_C", why);
}
// What the swing's trace gives the item where it strikes nothing: no blocking hit, the trace's two ends.
bool Swing(std::string& why) {
    void* const held = Held();
    void* const lib = R::FindClassDefaultObject(L"GameplayStatics");
    void* const make = lib ? R::FindFunction(R::ClassOf(lib), L"MakeHitResult") : nullptr;
    void* const fn = held ? R::FindDispatchFunctionCached(R::ClassOf(held), L"playerHitWith") : nullptr;
    FVector eye{};
    why = "the evil Erie's swing did not run";
    if (!make || !fn || !E::ReadMainPlayerCameraLocation(Me(), eye)) return false;
    const FRotator look = E::GetCameraRotation();
    const float pitch = look.Pitch * 0.0174533f, yaw = look.Yaw * 0.0174533f;
    const FVector end{eye.X + 200.f * std::cos(pitch) * std::cos(yaw), eye.Y + 200.f * std::cos(pitch) * std::sin(yaw),
                      eye.Z + 200.f * std::sin(pitch)};
    ue_wrap::ParamFrame hit(make), f(fn);
    const int32_t size = R::FindParamSize(make, L"ReturnValue");
    if (!hit.valid() || !f.valid() || size <= 0 || size != R::FindParamSize(fn, L"hit")) return false;
    std::vector<uint8_t> raw(static_cast<size_t>(size));
    return hit.Set<bool>(L"bBlockingHit", false) && hit.Set<FVector>(L"TraceStart", eye) && hit.Set<FVector>(L"TraceEnd", end) &&
           ue_wrap::Call(lib, hit) && hit.GetRaw(L"ReturnValue", raw.data(), size) && f.SetRaw(L"hit", raw.data(), size) &&
           f.Set<void*>(L"player", Me()) && ue_wrap::Call(held, f);
}
void WatchBalls() {
    Hear();
    for (void* const o : Live(kBall)) {
        const EL::ElementId eid = EL::Registry::Get().EidForActor(o);
        if (eid != EL::kInvalidId) g_balls.insert(static_cast<uint32_t>(eid));
        const R::SlotId slot = R::SlotOf(o);
        if (g_ballSeen[o] == slot) continue;
        g_ballSeen[o] = slot;
        if (!coop::world_actor_sync::IsMirroredActor(o)) ++g_ownBalls;
        UE_LOGI("[SMALL-DRILL] a small fireball here: id %d, mirror %d", eid == EL::kInvalidId ? 0 : static_cast<int>(eid),
                coop::world_actor_sync::IsMirroredActor(o) ? 1 : 0);
    }
}
std::string ReadBalls() {
    std::string s = "balls";
    for (const uint32_t id : g_balls) s += " " + std::to_string(id);
    return s + " live " + std::to_string(Exactly(kBall));
}
std::string MissingBall() {
    const SH::LaneCounters c = SH::GetCounters();
    std::string out = g_balls.size() == 1 ? "" : " balls=" + std::to_string(g_balls.size());
    if (IsGuest()) {
        if (!HeardPeer(kIgnite)) out += " burst-sound";
        if (c.hostedOwnMade != g_shots0.hostedOwnMade || c.hostedHeldTicked != g_shots0.hostedHeldTicked) out += " own-ball";
        if (c.hostedHeldExpired != g_shots0.hostedHeldExpired) out += " unconfirmed";
    } else {
        if (!HeardOwn(kIgnite)) out += " burst-sound";
        if (g_ownBalls != 1) out += " made=" + std::to_string(g_ownBalls);
    }
    return out;
}
void PutErieAway() { if (IsGuest()) EmptyHand(); }

// ---- flicker: a lamp's blink turns its whole group ----

std::map<std::wstring, std::string> g_lights0;

std::map<std::wstring, std::string> Lights() {
    std::map<std::wstring, std::string> out;
    std::map<void*, int> lit;
    for (void* const lamp : Live(L"ceilingLamp_C"))
        if (void* const root = Ref(lamp, L"belongsToRoot")) lit[root] += Flag(lamp, L"isActive") ? 1 : 0;
    for (const auto& [root, n] : lit) {
        bool on = false;
        const std::wstring key = IS::LightGroupKey(root);
        if (!key.empty() && LS::TryReadActive(root, on)) out[key] = (on ? "on/" : "off/") + std::to_string(n);
    }
    return out;
}
int Turned() {
    int n = 0;
    for (const auto& [key, was] : g_lights0) {
        const auto now = Lights();
        const auto it = now.find(key);
        const bool same = it != now.end() && it->second.substr(0, 2) == was.substr(0, 2);
        if (!same) UE_LOGI("[SMALL-DRILL] light group %ls: %s, was %s", key.c_str(), it == now.end() ? "gone" : it->second.c_str(), was.c_str());
        n += same ? 0 : 1;
    }
    return n;
}
bool NoteLights(std::string& why) {
    g_lights0 = Lights();
    why = "no lamp here belongs to a light group";
    return !g_lights0.empty();
}
// The guest takes the first group, the host the last: a lamp's own blink, sure to happen.
bool Blink(std::string& why) {
    why = "no lamp of a group blinked";
    if (g_lights0.empty()) return false;
    const std::wstring want = IsGuest() ? g_lights0.begin()->first : g_lights0.rbegin()->first;
    for (void* const lamp : Live(L"ceilingLamp_C")) {
        void* const root = Ref(lamp, L"belongsToRoot");
        if (!root || Flag(lamp, L"isBlinking") || IS::LightGroupKey(root) != want) continue;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(lamp), L"blink"));
        if (!f.valid() || !f.Set<float>(L"Weight", 1.f) || !ue_wrap::Call(lamp, f)) return false;
        UE_LOGI("[SMALL-DRILL] a lamp of group %ls blinked here (blinking %d)", want.c_str(), Flag(lamp, L"isBlinking") ? 1 : 0);
        return Flag(lamp, L"isBlinking");
    }
    return false;
}
std::string ReadLights() {
    std::string s;
    for (const auto& [key, state] : Lights()) s += Narrow(key) + "=" + state + " ";
    return s;
}
std::string MissingStill() { const int n = Turned(); return n ? " turned=" + std::to_string(n) : ""; }
std::string MissingTurn() { const int n = Turned(); return n == 1 ? "" : " turned=" + std::to_string(n); }

// ---- rope: one tied by its host, broken by its load ----

constexpr const wchar_t* kCup = L"/Game/objects/prop.prop_C";
constexpr uint16_t kRopeSeq = 0xFF02;   // the drill's rope in the host's owner space, clear of a player's
constexpr uint64_t kPullMs = 3000;
int g_ropes0 = 0, g_ends0 = 0;
ue_wrap::CachedObjRef g_rope;
uint64_t g_pulledAt = 0;

bool CountRopes(std::string&) {
    g_ropes0 = Exactly(L"rope_C");
    g_ends0 = Exactly(L"rope_broken_C");
    return true;
}
bool StandCups(std::string& why) {
    CountRopes(why);
    FVector a{}, b{};
    why = "the cups did not stand";
    return ByGuest(160.f, -45.f, a) && ByGuest(160.f, 45.f, b) && Stand(kCup, a, L"cup") && Stand(kCup, b, L"cup");
}
bool TieRope(std::string& why) {
    void* const a = Thing(0);
    void* const b = Thing(1);
    void* const mesh = a ? ue_wrap::prop::GetStaticMesh(a) : nullptr;
    FVector at{};
    why = "the rope was not tied";
    if (!H::EnsureResolved() || !b || !mesh || !E::TryGetActorLocation(a, at)) return false;
    void* const rope = H::SpawnCanonical(H::Kind::Rope, at, FRotator{});
    g_rope.Set(rope);
    return rope && H::AttachHead(rope, a, mesh, {at.X, at.Y, at.Z + 10.f}, {0.f, 0.f, 1.f}, b, false, false) &&
           H::WriteAttachedFlags(rope, true, true) &&
           coop::hook_anchor::SendCommit(kRopeSeq, H::Kind::Rope, rope) == coop::hook_anchor::CommitResult::AdoptedLocally;
}
std::string ReadRope() {
    return "ropes " + std::to_string(Exactly(L"rope_C") - g_ropes0) + " ends " + std::to_string(Exactly(L"rope_broken_C") - g_ends0);
}
std::string MissingRope() { return Exactly(L"rope_C") - g_ropes0 == 1 ? "" : " rope"; }
bool PullRope(std::string& why) {
    void* const a = Thing(0);
    FVector at{};
    why = "the rope or its cup is gone";
    if (!g_rope.Get() || !a || !E::TryGetActorLocation(a, at)) return false;
    g_pulledAt = Now();
    return E::SetActorLocation(a, {at.X, at.Y, at.Z + 4000.f});
}
// The load first; a tie that held it is broken by the engine's own word for a break, the body a load would run.
void WatchPull() {
    if (IsGuest() || !g_pulledAt) return;
    void* const rope = g_rope.Get();
    if (rope && Now() - g_pulledAt < kPullMs) return;
    g_pulledAt = 0;
    UE_LOGI("[SMALL-DRILL] the rope %s", rope ? "held its load: broken by the break's own event" : "broke under its load");
    ue_wrap::ParamFrame f(rope ? R::FindDispatchFunctionCached(R::ClassOf(rope),
        L"BndEvt__rope_PhysicsConstraint_K2Node_ComponentBoundEvent_1_ConstraintBrokenSignature__DelegateSignature") : nullptr);
    if (f.valid()) ue_wrap::Call(rope, f);
}
std::string MissingEnds() {
    return std::string(Exactly(L"rope_C") == g_ropes0 ? "" : " rope-stands") +
           (Exactly(L"rope_broken_C") - g_ends0 == 2 ? "" : " ends=" + std::to_string(Exactly(L"rope_broken_C") - g_ends0));
}

// ---- hand: Erie's severed hand, left alone ----

constexpr float kLoneCm = 5000.f;    // the game's own radius, for the players round the hand and the beds round the player
constexpr float kOnBedCm = 250.f;
uint64_t g_loneBefore = 0;

float NearestBed(const FVector& at, void** bed = nullptr) {
    float best = 1e9f;
    for (void* const b : OfKind(L"bed_C")) {
        FVector p{};
        if (!E::TryGetActorLocation(b, p) || Apart(p, at) >= best) continue;
        best = Apart(p, at);
        if (bed) *bed = b;
    }
    return best;
}
// The guest first goes to a bed, when it stands far from them all.
bool GoToBed(std::string& why) {
    FVector me{}, at{};
    void* bed = nullptr;
    why = "no bed here";
    if (!E::TryGetActorLocation(Me(), me)) return false;
    if (NearestBed(me, &bed) < kLoneCm - 800.f) return true;
    return bed && E::TryGetActorLocation(bed, at) && Go({at.X, at.Y, at.Z + 130.f});
}
std::string MissingBed() {
    FVector at{};
    if (IsGuest() ? !E::TryGetActorLocation(Me(), at) : !ByGuest(0.f, 0.f, at)) return " body";
    return NearestBed(at) < kLoneCm - 500.f ? "" : " bed";
}
bool Ground(const FVector& from, float turn, float far, FVector& at) {
    float z = 0.f;
    at = {from.X + far * std::cos(turn), from.Y + far * std::sin(turn), from.Z};
    if (!coop::dev::drill_props::FloorAt(Me(), at.X, at.Y, from.Z + 6000.f, 16000.f, 100.f, &z)) return false;
    at.Z = z + 110.f;
    return true;
}
// The host goes where no bed is near it, so the bed is the guest's; the hand lies away from both.
bool StandHand(std::string& why) {
    FVector guest{}, mine{}, hand{};
    why = "slot 1 has no body, or no bed near it";
    if (!ByGuest(0.f, 0.f, guest) || NearestBed(guest) > kLoneCm - 300.f) return false;
    why = "no ground for the host far from every bed";
    bool found = false;
    for (int i = 0; i < 48 && !found; ++i)
        found = Ground(guest, 0.7854f * static_cast<float>(i % 8), 15000.f + 4000.f * static_cast<float>(i / 8), mine) &&
                NearestBed(mine) > kLoneCm + 1500.f;
    if (!found) return false;
    why = "no ground for the hand far from both players";
    found = false;
    for (int i = 0; i < 24 && !found; ++i)
        found = Ground(guest, 0.7854f * static_cast<float>(i % 8), 6500.f + 1500.f * static_cast<float>(i / 8), hand) &&
                Apart(hand, mine) > kLoneCm + 1500.f && NearestBed(hand) > 1000.f;
    return found && Go(mine) && Stand(L"/Game/objects/prop_hook_erie.prop_hook_erie_C", hand);
}
bool LeaveAlone(std::string& why) {
    why = "the hand's timer did not run";
    g_loneBefore = IsGuest() ? coop::spawn_authority::RefusalCount("hookErie.loneTimer") : 0;
    return Thing(0) && Put(Thing(0), L"lone", static_cast<int32_t>(5)) && CallBare(Thing(0), L"loneTimer");
}
std::string ReadHand() {
    FVector at{};
    void* bed = nullptr;
    if (!Thing(0) || !E::TryGetActorLocation(Thing(0), at)) return "nohand";
    if (NearestBed(at, &bed) > kOnBedCm || !E::TryGetActorLocation(bed, at)) return "nobed";
    return "bed " + std::to_string(std::lround(at.X)) + " " + std::to_string(std::lround(at.Y)) + " " + std::to_string(std::lround(at.Z));
}
std::string MissingHand() {
    std::string out = ReadHand() == "nobed" || ReadHand() == "nohand" ? " bed" : "";
    if (IsGuest() && coop::spawn_authority::RefusalCount("hookErie.loneTimer") == g_loneBefore) out += " refusal";
    return out;
}
void ComeBack() { GoHome(); }

// ---- sounds: a salt lamp licked, a trampoline jumped on, a clock at a join ----

constexpr const wchar_t* kLick = L"/Game/audio/effects/eat.eat";

bool StandSaltLamp(std::string& why) {
    FVector at{};
    HearFrom();
    why = "the salt lamp did not stand";
    return ByGuest(120.f, 0.f, at) && Stand(L"/Game/objects/prop_saltLamp.prop_saltLamp_C", at);
}
bool GuestListens(std::string&) { HearFrom(); return true; }
bool Lick(std::string& why) { why = "the lamp's action did not run"; return Use(Thing(0), 4); }
std::string ReadNothing() { return "-"; }
std::string MissingLick() { return (IsGuest() ? HeardOwn(kLick) : HeardPeer(kLick)) ? "" : " lick"; }

bool StandTrampoline(std::string& why) {
    FVector at{};
    HearFrom();
    why = "the trampoline did not stand";
    return ByGuest(260.f, 0.f, at) && Stand(L"/Game/objects/prop_trampoline.prop_trampoline_C", at);
}
bool Jump(std::string& why) {
    FVector at{};
    why = "the guest was not set over the trampoline";
    return Thing(0) && E::TryGetActorLocation(Thing(0), at) && Go({at.X, at.Y, at.Z + 420.f});
}
std::string MissingSpring() {
    namespace SC = coop::sound_catalog;
    return (IsGuest() ? HeardOwn(SC::kSpringPath) : HeardPeer(SC::kSpringPath)) ? "" : " spring";
}
void LeaveTrampoline() { if (IsGuest()) GoHome(); }

// A clock comes to its strike's bells by one entry of its graph, fifteen seconds and a half after it began.
UE_FACT_FN(kRowClockGraph, "dev.small_things_drill", L"prop_gclock_C", L"ExecuteUbergraph_prop_gclock", Declared);
constexpr int kClockTag = 0x4434434C;   // 'D4CL'
constexpr int32_t kBells = 70;
constexpr uint64_t kToBellsMs = 15500, kJoinedMs = 12000;   // the second: the lane's own ten seconds and a margin
ue_wrap::CachedObjRef g_clock;
bool g_clockWatched = false;
std::vector<uint64_t> g_strikes;   // when each began
uint64_t g_inWorldAt = 0;

void OnClockGraph(const sg::Call& c) {
    static R::ParamOffset s_entry(L"EntryPoint");
    const int32_t off = s_entry.Of(c.function);
    if (off < 0 || !c.locals || *reinterpret_cast<const int32_t*>(c.locals + off) != kBells) return;
    int32_t hour = -1, minute = -1, day = -1;
    ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day);
    g_strikes.push_back(Now() - kToBellsMs);
    UE_LOGI("[SMALL-DRILL] a clock here struck %.1f s ago, now %d:%02d; this world %s", kToBellsMs / 1000.0, hour, minute,
            g_inWorldAt ? "stands" : "is still being joined");
}

bool TakeClock(std::string& why) {
    void* const clock = g_clock.Get();
    why = "no clock was stood before the guest joined";
    if (clock) Adopt(clock);
    return clock != nullptr;
}
std::string ReadClock() { return Thing(0) ? "clock" : "noclock"; }
std::string MissingQuiet() {
    if (!Thing(0)) return " clock";
    if (!IsGuest()) return g_strikes.empty() ? " never-struck" : "";
    if (!g_inWorldAt || Now() - g_inWorldAt < kJoinedMs + kToBellsMs + 3000) return " wait";
    int early = 0;
    for (const uint64_t at : g_strikes) early += at < g_inWorldAt + kJoinedMs ? 1 : 0;
    return early ? " struck=" + std::to_string(early) : "";
}

}  // namespace

void StandClock() {
    FVector at{};
    if (g_clock.Get() || !Me() || !E::TryGetActorLocation(Me(), at)) return;
    const FVector f = E::GetActorForwardVector(Me());
    void* const clock = Stand(L"/Game/objects/prop_gclock.prop_gclock_C", {at.X + f.X * 220.f, at.Y + f.Y * 220.f, at.Z + 40.f});
    DropThings(false);
    g_clock.Set(clock);
    UE_LOGI("[SMALL-DRILL] host: a clock %s before anyone joined", clock ? "stands" : "did not stand");
}
void WatchClock(coop::net::Session* s) {
    if (!g_clockWatched) g_clockWatched = sg::WatchName(kRowClockGraph, kClockTag, nullptr, &OnClockGraph);   // after the body: bells that rang
    if (!g_inWorldAt && s->connected() && coop::net_pump::HasAnnouncedWorldReady()) g_inWorldAt = Now();
}
void ForgetClock() { g_inWorldAt = 0; }

const std::vector<Part>& WorldParts() {
    static const std::vector<Part> parts = {
        {"erieball", true, false, &HostListens, &TakeErie, &Swing, &ReadBalls, &MissingBall, &WatchBalls, &PutErieAway},
        {"flicker", true, false, &NoteLights, &NoteLights, &Blink, &ReadLights, &MissingStill},
        {"flicker", false, false, &NoteLights, &NoteLights, &Blink, &ReadLights, &MissingTurn},
        {"rope", false, false, &StandCups, &CountRopes, &TieRope, &ReadRope, &MissingRope},
        {"rope", false, true, nullptr, nullptr, &PullRope, &ReadRope, &MissingEnds, &WatchPull},
        {"hand", true, false, nullptr, nullptr, &GoToBed, &ReadNothing, &MissingBed},
        {"hand", false, false, &StandHand, &LeaveAlone, &LeaveAlone, &ReadHand, &MissingHand, nullptr, &ComeBack},
        {"sounds", true, false, &StandSaltLamp, &GuestListens, &Lick, &ReadNothing, &MissingLick, &Hear},
        {"sounds", true, false, &StandTrampoline, &GuestListens, &Jump, &ReadNothing, &MissingSpring, &Hear, &LeaveTrampoline},
        {"sounds", false, false, &TakeClock, nullptr, nullptr, &ReadClock, &MissingQuiet, nullptr, nullptr, 30},
    };
    return parts;
}

}  // namespace coop::dev::small_things
