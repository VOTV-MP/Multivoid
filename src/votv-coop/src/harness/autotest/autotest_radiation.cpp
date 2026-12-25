// harness/autotest/autotest_radiation.cpp -- TEST-ONLY: a friend's body near a radioactive crystal costs the host
// nothing, on two peers.
//
// The client walks 30 m from the host with the director. The host sets a prop_radCrystal 1.5 m past them, on the host
// alone: what the case needs is the host's machine judging the body of a friend who takes no harm on their own. The
// crystal's component judges every player body in its radius and writes this machine's saved maximum health, so the
// host reads that number after each tick of that one component. The dose is (1 - distance / radius) to the power of 1
// / strength, for a crystal the 25th: half a unit at 1.5 m, nothing at the host's 30 m. FAIL when the number falls,
// and FAIL when the friend's body takes irradiation over 200 ticks with no loss. Then the control: the host walks up
// to the crystal, and the number must fall for their own body. Before the verdict the client says how many crystals
// stand within the radius of their body, and one more than before the spawn is INVALID. Everything the drill changes
// is put back on every way out.
// Gated by VOTVCOOP_RUN_RADIATION; the folder is VOTVCOOP_CAN_DIR. The host says `rig: VERDICT radiation`.

#include "harness/autotest.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "gt_wait.h"  // co-located private header

#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_props.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace CR = ue_wrap::class_resolve;
namespace DR = coop::director;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace V = ue_wrap::vitals;
using coop::rig_verdict::Outcome;
using disc_drill::OnGameThread;
using ue_wrap::FVector;

UE_FACT_FN(kRowRadiationTick, "dev.radiation_drill", L"comp_radiation_C", L"ReceiveTick", Declared);

constexpr int   kWatchTag   = 0x52414454;  // 'RADT'
constexpr int   kCountedTicks = 200;
constexpr float kStandCm    = 3000.f;      // the client's walk from the host
constexpr float kStandReachCm = 150.f;
constexpr float kAgreeCm    = 200.f;       // the client's word of their place against the host's read of their body
constexpr float kMovedCm    = 100.f;
constexpr float kFloorOffCm = 1500.f;      // a floor further than this from the friend's height is another storey
constexpr float kNearCm     = 150.f;       // the crystal from the friend
constexpr float kFriendMaxCm = 300.f;      // further than this the dose is under a fifth of a unit a tick
constexpr float kMineMinCm  = 2000.f;      // nearer than this my own body could take a dose
constexpr float kOwnReachCm = 250.f;       // the control's walk ends this near the crystal
constexpr float kEps        = 1e-4f;

float Flat(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

float Dist(const FVector& a, const FVector& b) {
    const float dz = a.Z - b.Z;
    return std::sqrt(Flat(a, b) * Flat(a, b) + dz * dz);
}

void* LocalPawn() { return coop::players::Registry::Get().Local(); }

void* PuppetActor(uint8_t slot) {
    coop::RemotePlayer* const p = coop::players::Registry::Get().Puppet(slot);
    return p && p->valid() ? p->GetActor() : nullptr;
}

float FloatAt(void* obj, int32_t off) {
    float v = 0.f;
    std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v;
}

void SetFloatAt(void* obj, int32_t off, float v) { std::memcpy(static_cast<uint8_t*>(obj) + off, &v, sizeof(v)); }

// The live crystals' places, this machine's.
std::vector<FVector> CrystalPlaces() {
    struct Ctx {
        std::vector<FVector> out;
    } ctx;
    if (void* const cls = OI::ClassByName(L"prop_radCrystal_C"))
        OI::ForEachInstance(cls, [](void* raw, void* obj, int32_t) {
            FVector p{};
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") && E::TryGetActorLocation(obj, p))
                static_cast<Ctx*>(raw)->out.push_back(p);
        }, &ctx);
    return ctx.out;
}

int Within(const std::vector<FVector>& places, const FVector& body, float radius) {
    return static_cast<int>(std::count_if(places.begin(), places.end(),
                                          [&](const FVector& p) { return Dist(p, body) <= radius; }));
}

// The game's own test of what this machine's player wears.
bool WearsHazsuit(void* me, bool& read) {
    read = false;
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    void* const fn = lib ? R::FindFunction(R::ClassOf(lib), L"hasEquipment") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    f.Set(L"name", ue_wrap::fname_utils::StringToFName(L"hazsuit"));
    f.Set<void*>(L"__WorldContext", me);
    if (!ue_wrap::Call(lib, f)) return false;
    read = true;
    return f.Get<bool>(L"return");
}

// ---- the host's state, game thread only ----

enum class Arm { Off, Friend, Own };
enum class Result { None, Pass, Fail, Invalid };

struct Host {
    Arm arm = Arm::Off;
    Result result = Result::None;
    std::string why;

    ue_wrap::CachedObjRef crystal, comp, puppet, me;
    int32_t radiusOff = -1;
    int32_t irrOff = -1;
    float radius = 0.f;
    FVector at{};  // where the crystal was set

    bool saved = false;  // the four numbers below are what goes back
    float maxHealth = 0.f, health = 0.f, irradiation = 0.f, puppetIrradiation = 0.f;

    int ticks = 0;
    int counted = 0;
    bool friendRose = false;
    float friendIrradiation = 0.f;
    FVector firstPuppet{}, firstMe{}, firstCrystal{};

    std::shared_ptr<DR::BackgroundWalk> walk;
};
Host g;

// Ends the arm. A failed or unmeasured one stops the crystal at once: a radius of nothing is in no camera's reach.
void Decide(Result result, const std::string& why) {
    g.arm = Arm::Off;
    g.result = result;
    g.why = why;
    void* const comp = g.comp.Get();
    if (result != Result::Pass && comp) SetFloatAt(comp, g.radiusOff, 0.f);
}

void Unmeasured(const char* why) {
    UE_LOGW("radiation: INVALID %hs", why);
    Decide(Result::Invalid, why);
}

// The distance of the friend's body from the crystal, in metres; -1 unread.
float FriendMetres() {
    FVector p{};
    void* const puppet = g.puppet.Get();
    return puppet && E::TryGetActorLocation(puppet, p) ? Dist(p, g.at) / 100.f : -1.f;
}

// Says which actors the component's last tick judged, in its own order.
void SayJudged(const char* who) {
    void* const comp = g.comp.Get();
    const int32_t off = comp ? R::FindPropertyOffset(R::ClassOf(comp), L"a") : -1;
    if (off < 0) return UE_LOGW("radiation: the component's list did not resolve");
    struct {
        void** data;
        int32_t num, max;
    } list{};
    std::memcpy(&list, static_cast<const uint8_t*>(comp) + off, sizeof(list));
    std::wstring names;
    for (int32_t i = 0; list.data && i < list.num && i < 12; ++i) {
        void* const obj = list.data[i];
        names += i ? L", " : L"";
        if (!obj || !R::IsLive(obj)) names += L"(gone)";
        else if (obj == g.me.Raw()) names += L"MY BODY";
        else if (obj == g.puppet.Raw()) names += L"THE FRIEND'S BODY";
        else names += R::ClassNameOf(obj);
    }
    UE_LOGI("radiation: %hs, tick %d judged %d actor(s): %ls", who, g.ticks, list.num, names.c_str());
}

// The saved number fell to `now`.
void SayLoss(float now) {
    char line[256];
    std::snprintf(line, sizeof(line),
                  "my saved maximum health fell by %.3f (%.3f to %.3f) at tick %d, with the friend's body %.1f m from "
                  "the crystal",
                  g.maxHealth - now, g.maxHealth, now, g.ticks, FriendMetres());
    UE_LOGW("radiation: FAIL %hs", line);
    Decide(Result::Fail, line);
}

// One tick of the crystal's component with the friend's body beside it and the host's too far for a dose.
void FriendTick() {
    float maxHealth = 0.f;
    if (!V::Read(V::Field::MaxHealth, &maxHealth)) return Unmeasured("the saved maximum health did not read");
    if (g.maxHealth - maxHealth > kEps) return SayLoss(maxHealth);
    void* const puppet = g.puppet.Get();
    void* const me = g.me.Get();
    void* const crystal = g.crystal.Get();
    FVector body{}, mine{}, place{}, eye{};
    if (!puppet || !me || !crystal || !E::TryGetActorLocation(puppet, body) || !E::TryGetActorLocation(me, mine) ||
        !E::TryGetActorLocation(crystal, place) || !E::ReadMainPlayerCameraLocation(me, eye))
        return Unmeasured("a body, the crystal or my camera did not read");
    const float irradiation = FloatAt(puppet, g.irrOff);
    if (irradiation - g.puppetIrradiation > kEps) {
        g.friendRose = true;
        g.friendIrradiation = irradiation;
    }
    if (Dist(body, place) > kFriendMaxCm) return Unmeasured("the friend's body is not beside the crystal");
    if (Dist(mine, place) < kMineMinCm) return Unmeasured("my own body is near the crystal");
    if (Dist(eye, place) > 2.f * g.radius) return Unmeasured("my camera is beyond twice the radius");
    if (g.counted == 0) {
        g.firstPuppet = body;
        g.firstMe = mine;
        g.firstCrystal = place;
    } else if (Dist(body, g.firstPuppet) > kMovedCm || Dist(mine, g.firstMe) > kMovedCm ||
               Dist(place, g.firstCrystal) > kMovedCm) {
        return Unmeasured("a body or the crystal moved while the ticks were counted");
    }
    if (++g.counted < kCountedTicks) return;
    char line[256];
    if (g.friendRose) {
        std::snprintf(line, sizeof(line),
                      "the friend's body took irradiation (%.2f) over %d ticks %.1f m from the crystal, "
                      "with no maximum health lost", g.friendIrradiation, g.counted, FriendMetres());
        UE_LOGW("radiation: FAIL %hs", line);
        return Decide(Result::Fail, line);
    }
    UE_LOGI("radiation: PASS %d ticks with the friend's body %.1f m from the crystal: my maximum health stands and "
            "their body took no irradiation", g.counted, FriendMetres());
    Decide(Result::Pass, "");
}

// The control: the first loss the host's own body costs them ends it, long before it could harm them.
void OwnTick() {
    float irradiation = 0.f, maxHealth = 0.f;
    if (!V::Read(V::Field::Irradiation, &irradiation) || !V::Read(V::Field::MaxHealth, &maxHealth))
        return Unmeasured("my irradiation or my saved maximum health did not read");
    if (g.maxHealth - maxHealth <= kEps) return;
    FVector mine{};
    void* const me = g.me.Get();
    const float metres = me && E::TryGetActorLocation(me, mine) ? Dist(mine, g.at) / 100.f : -1.f;
    UE_LOGI("radiation: PASS my own body still costs me beside the crystal (maximum health %.2f to %.2f, irradiation "
            "%.2f, at %.1f m)", g.maxHealth, maxHealth, irradiation, metres);
    if (g.walk) DR::CancelBackgroundWalk(*g.walk);
    if (void* const comp = g.comp.Get()) SetFloatAt(comp, g.radiusOff, 0.f);
    Decide(Result::Pass, "");
}

void OnRadiationTick(const SG::Call& call) {
    if (g.arm == Arm::Off || call.object != g.comp.Raw()) return;
    ++g.ticks;
    if (g.ticks <= 2 || g.ticks % 100 == 0) SayJudged(g.arm == Arm::Friend ? "the friend's leg" : "my own leg");
    if (g.arm == Arm::Friend) FriendTick();
    else OwnTick();
}

// ---- the host ----

void MarkBeforeFinish(void*, void* actor) { coop::prop_echo_suppress::MarkMirrorSpawn(actor); }

// Where the crystal goes: beside the friend, on the side away from the host.
bool CrystalPlace(void* me, const FVector& mine, const FVector& body, FVector& out) {
    const float apart = Flat(mine, body);
    const float along = apart + kNearCm;
    out = {mine.X + (body.X - mine.X) / apart * along, mine.Y + (body.Y - mine.Y) / apart * along, body.Z};
    float floor = 0.f;
    if (!coop::dev::drill_props::FloorAt(me, out.X, out.Y, body.Z + kFloorOffCm, 2.f * kFloorOffCm, 100.f, &floor))
        return false;
    out.Z = floor + 30.f;
    return true;
}

// Notes what the drill may change, sets the crystal and arms the count, all in one task so that no tick comes between.
void SetCrystal() {
    void* const me = LocalPawn();
    void* const puppet = PuppetActor(1);
    FVector mine{}, body{}, place{};
    if (!me || !puppet || !E::TryGetActorLocation(me, mine) || !E::TryGetActorLocation(puppet, body))
        return Unmeasured("my body or the friend's did not read");
    bool read = false;
    const bool suited = WearsHazsuit(me, read);
    if (!read) return Unmeasured("the game's equipment test did not dispatch");
    if (suited) return Unmeasured("the host wears a hazsuit");
    g.irrOff = R::FindPropertyOffset(R::ClassOf(puppet), L"irradiation");
    if (g.irrOff < 0 || !V::Read(V::Field::MaxHealth, &g.maxHealth) || !V::Read(V::Field::Health, &g.health) ||
        !V::Read(V::Field::Irradiation, &g.irradiation) || g.maxHealth < 10.f)
        return Unmeasured("the vitals to be put back did not read, or the maximum health is under 10");
    g.puppetIrradiation = FloatAt(puppet, g.irrOff);
    g.me.Set(me);
    g.puppet.Set(puppet);
    g.saved = true;

    void* const cls = CR::ResolveClass(L"prop_radCrystal_C", ue_wrap::prop::PropFamily(), CR::Load::Immediate).cls;
    if (!cls) return Unmeasured("the crystal's class did not load");
    if (!CrystalPlace(me, mine, body, place)) return Unmeasured("no floor past the friend");
    void* crystal = nullptr;
    {
        coop::prop_echo_suppress::ScopedMirrorSpawn scope;
        crystal = E::SpawnActor(cls, place, false, &MarkBeforeFinish, nullptr);
    }
    if (!crystal) return Unmeasured("the crystal did not spawn");
    // Known to the prop census from birth, so it is never taken for a new prop and sent to the friend.
    coop::prop_element_tracker::MarkKnownKeyedProp(crystal);
    g.crystal.Set(crystal);

    const int32_t compOff = R::FindPropertyOffset(cls, L"radComp");
    void* comp = nullptr;
    if (compOff >= 0) std::memcpy(&comp, static_cast<const uint8_t*>(crystal) + compOff, sizeof(comp));
    if (!comp) return Unmeasured("the crystal has no radiation component");
    g.radiusOff = R::FindPropertyOffset(R::ClassOf(comp), L"radius");
    const int32_t strengthOff = R::FindPropertyOffset(R::ClassOf(comp), L"strength");
    if (g.radiusOff < 0 || strengthOff < 0) return Unmeasured("the component's radius or strength did not resolve");
    g.comp.Set(comp);
    g.radius = FloatAt(comp, g.radiusOff);
    g.at = place;
    UE_LOGI("radiation: the crystal stands %.1f m from the friend's body and %.1f m from me; radius %.0f, strength "
            "%.3f", Dist(body, place) / 100.f, Dist(mine, place) / 100.f, g.radius, FloatAt(comp, strengthOff));
    g.arm = Arm::Friend;
}

// Destroys the crystal and puts back the four numbers. Every way out of the host's run comes here.
void PutBack() {
    g.arm = Arm::Off;
    if (g.walk) DR::CancelBackgroundWalk(*g.walk);
    if (void* const crystal = g.crystal.Get()) {
        coop::prop_echo_suppress::MarkIncomingDestroy(crystal);
        E::DestroyActor(crystal);
    }
    SG::UnwatchName(kRowRadiationTick, kWatchTag, nullptr, &OnRadiationTick);
    if (!g.saved) return;
    bool ok = V::Write(V::Field::MaxHealth, g.maxHealth);
    ok = V::Write(V::Field::Health, g.health) && ok;
    ok = V::Write(V::Field::Irradiation, g.irradiation) && ok;
    if (void* const puppet = g.puppet.Get()) SetFloatAt(puppet, g.irrOff, g.puppetIrradiation);
    UE_LOGI("radiation: put back maximum health %.2f, health %.2f, irradiation %.2f and the friend's %.2f%hs",
            g.maxHealth, g.health, g.irradiation, g.puppetIrradiation, ok ? "" : " (a write FAILED)");
}

// Polls the arm's end on the game thread. False when `seconds` passed with it undecided.
bool AwaitArm(int seconds) {
    return PS::WaitFor("the arm's end", seconds, [] {
        bool done = false;
        OnGameThread([&] {
            if (g.arm == Arm::Own && g.walk && g.walk->state.load() == 2)
                Unmeasured("my walk to the crystal failed");
            done = g.result != Result::None;
        });
        return done;
    }, false);
}

bool AwaitText(const char* name, int seconds, std::string& out) {
    return PS::WaitFor(name, seconds, [&] { return PS::Peek(name, out); }, false);
}

void HostArms() {
    if (!SG::WatchName(kRowRadiationTick, kWatchTag, nullptr, &OnRadiationTick))
        return OnGameThread([] { Unmeasured("the watch on the component's tick was refused"); });

    std::string text;
    FVector stand{};
    if (!AwaitText("rad-stand", 600, text))
        return OnGameThread([] { Unmeasured("the client never said where they stand"); });
    if (sscanf_s(text.c_str(), "ok %f %f %f", &stand.X, &stand.Y, &stand.Z) != 3) {
        const std::string why = "the client could not take their place: " + text;
        return OnGameThread([&] { Unmeasured(why.c_str()); });
    }
    if (!WaitGT("the friend's body where they say they stand", 30, [&] {
            void* const me = LocalPawn();
            void* const puppet = PuppetActor(1);
            FVector mine{}, body{};
            return me && puppet && E::TryGetActorLocation(me, mine) && E::TryGetActorLocation(puppet, body) &&
                   Flat(body, stand) <= kAgreeCm && Flat(body, mine) >= kStandCm - 500.f;
        }, false))
        return OnGameThread([] { Unmeasured("the friend's body does not stand 30 m from me where they say"); });

    OnGameThread([] { SetCrystal(); });
    if (!AwaitArm(120)) {
        OnGameThread([] {
            if (g.result == Result::None) {
                char why[128];
                std::snprintf(why, sizeof(why), "%d of %d ticks counted (%d seen) in 120 s", g.counted, kCountedTicks,
                              g.ticks);
                Unmeasured(why);
            }
        });
    }
    bool go = false;
    OnGameThread([&] { go = g.result == Result::Pass; });
    if (!go) return;

    OnGameThread([] {
        g.result = Result::None;
        g.walk = DR::StartBackgroundWalk(g.at, kOwnReachCm, 60, false, nullptr, false, /*walkFromHere=*/true);
        g.arm = Arm::Own;
    });
    if (!AwaitArm(60))
        return OnGameThread([] {
            if (g.result == Result::None) Unmeasured("my own body cost me nothing within 60 s");
        });
    OnGameThread([] {
        float health = 0.f, dead = 0.f;
        if (g.result == Result::Pass &&
            (!V::Read(V::Field::Health, &health) || !V::Read(V::Field::Dead, &dead) || health <= 0.f || dead != 0.f))
            Unmeasured("the host did not live through the control");
    });
}

// The client's count of crystals round their body, against the one taken before the spawn. INVALID when it grew.
void CheckTheGuest() {
    float radius = 0.f;
    OnGameThread([&] { radius = g.radius > 0.f ? g.radius : 5000.f; });
    PS::Mark("rad-count", std::to_string(radius));
    std::string text;
    int before = 0, now = 0;
    const bool said = AwaitText("rad-counted", 60, text) && sscanf_s(text.c_str(), "%d %d", &before, &now) == 2;
    OnGameThread([&] {
        if (!said) return Unmeasured("the client did not say how many crystals they hold");
        UE_LOGI("radiation: the client holds %d crystal(s) within the radius, %d before the spawn", now, before);
        if (now > before) Unmeasured("the crystal reached the guest");
    });
}

void RunHost() {
    if (!disc_drill::HostWorldUp())
        return coop::rig_verdict::Say("radiation", Outcome::Invalid, "the host's world never settled");
    HostArms();
    // A FAIL is said at once: whatever the guest holds, this machine's number fell for the friend's body.
    bool ask = false;
    OnGameThread([&] { ask = g.crystal.Raw() != nullptr && g.result != Result::Fail; });
    if (ask) CheckTheGuest();
    PS::Mark("rad-over");
    Result result = Result::None;
    std::string why;
    OnGameThread([&] {
        PutBack();
        result = g.result;
        why = g.why;
    });
    const Outcome outcome = result == Result::Pass ? Outcome::Pass
                            : result == Result::Fail ? Outcome::Fail : Outcome::Invalid;
    coop::rig_verdict::Say("radiation", outcome, why.empty() ? nullptr : "%s", why.c_str());
}

// ---- the client ----

// Walks to a place `kStandCm` from the host's body, from where this player stands: no stage moves them for it.
bool WalkOff(FVector& stand) {
    std::shared_ptr<DR::BackgroundWalk> walk;
    OnGameThread([&] {
        void* const me = LocalPawn();
        void* const host = PuppetActor(0);
        FVector at{};
        if (!me || !host || !E::TryGetActorLocation(host, at)) return;
        const std::vector<FVector> points = DR::ReachableStandpoints(me, at, kStandCm, 16, kStandReachCm);
        if (points.empty()) return;
        walk = DR::StartBackgroundWalk(points.front(), kStandReachCm, 180, false, nullptr, false,
                                       /*walkFromHere=*/true);
    });
    if (!walk || !PS::WaitFor("the walk off", 200, [&] { return walk->state.load() != 0; }, false) ||
        walk->state.load() != 1)
        return false;
    bool read = false;
    OnGameThread([&] {
        void* const me = LocalPawn();
        read = me && E::TryGetActorLocation(me, stand);
    });
    return read;
}

void RunClient() {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) {
        PS::Mark("rad-stand", "no join");
        return;
    }
    FVector stand{};
    if (!meet::WalkToHost("radiation") || !WalkOff(stand)) {
        PS::Mark("rad-stand", "no route 30 m from the host");
        UE_LOGI("radiation: DONE on client, no place taken");
        return;
    }
    std::vector<FVector> before;
    OnGameThread([&] { before = CrystalPlaces(); });
    char text[96];
    std::snprintf(text, sizeof(text), "ok %.1f %.1f %.1f", stand.X, stand.Y, stand.Z);
    PS::Mark("rad-stand", text);

    std::string said;
    PS::WaitFor("the host's end", 600, [&] {
        std::string unused;
        return PS::Peek("rad-count", said) || PS::Peek("rad-over", unused);
    }, false);
    float radius = 0.f;
    if (sscanf_s(said.c_str(), "%f", &radius) == 1) {
        int was = 0, now = 0;
        bool read = false;
        OnGameThread([&] {
            FVector body{};
            void* const me = LocalPawn();
            if (!me || !E::TryGetActorLocation(me, body)) return;
            was = Within(before, body, radius);
            now = Within(CrystalPlaces(), body, radius);
            read = true;
        });
        if (read) PS::Mark("rad-counted", std::to_string(was) + " " + std::to_string(now));
    }
    UE_LOGI("radiation: DONE on client");
}

}  // namespace

DWORD WINAPI RadiationThread(LPVOID /*arg*/) {
    if (!PS::Begin("radiation")) return 0;
    if (IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace harness::autotest
