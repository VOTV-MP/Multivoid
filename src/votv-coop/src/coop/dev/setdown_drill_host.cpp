// coop/dev/setdown_drill_host.cpp -- the host's half of the set-down drill; see coop/dev/setdown_drill.h.
//
// Pick the prop: of the live props, a class of its own that is heavy, so that the figure's capsule and it block each other,
// and too tall to step up onto. Spawn one fresh instance of it on measured open ground before the client's puppet and say
// ready once it rests. It pushes nothing. A case begins when the client's hand lets the prop go (the prop leaves the held
// stream of a peer) and is sampled every tick: a line four times a second and a summary at its end. Clear ends at the
// client's done line and judges nothing. Press judges the let-go's own row: PASS when the host's End comes with the body
// awake, FAIL when the row stays open beside the guest, and after the End the host's body is measured until it sleeps, the
// guest's own row opens or the client's done line comes.

#include "setdown_drill_detail.h"

#include "coop/creatures/kerfur_entity.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_ground.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/active_drive.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_rules.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_skel_physics.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::setdown_drill::detail::host {
namespace {

namespace R  = ue_wrap::reflection;
namespace P  = ue_wrap::profile;
namespace PR = ue_wrap::prop;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace DG = coop::dev::drill_ground;
namespace PD = coop::prop_drive_host;
namespace PL = coop::players;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr uint64_t kLineMs      = 250;      // the sample lines, four a second
constexpr uint64_t kDoneBoundMs = 120000;   // a set-down to the client's done line
constexpr float    kStillCm     = 0.5f;     // the prop stands still while it stays within these of where the stretch began
constexpr float    kStillDeg    = 0.5f;

// What makes a live prop one the drill can use: heavy, taller than a character steps up, small enough to drag, upright.
constexpr float  kOverStepCm  = 8.f;     // its bounds at least this much taller than the step height
constexpr float  kTallestCm   = 200.f;
constexpr float  kSideMinCm   = 25.f;    // each side of its footprint
constexpr float  kSideMaxCm   = 150.f;
constexpr int    kBlockResponse = 2;     // ECollisionResponse::ECR_Block
constexpr float  kUprightDeg  = 5.f;     // roll and pitch
constexpr size_t kClassLines  = 40;      // the candidate classes logged
constexpr size_t kClassTries  = 3;       // the classes spawned, when one topples before it rests

// The push's reach, stated here on its own: a drill does not judge the rule by the rule's own code.
constexpr float    kReachCm = 150.f;
// How long the let-go's row may stay open on its own rest clock with the body awake and the guest within reach: the rest
// time, one probe, and 100 ms.
constexpr uint64_t kOpenBoundMs = coop::prop_drive_rules::kRestMs + coop::prop_drive_rules::kRestProbeMs + 100;

enum class Step { WaitPeer, Spawn, Bind, WaitDrop, Sample, Measure, Held, Done };   // Held: setdown_drill_held.cpp

// A candidate class, and the live instance of it that was measured.
struct Pick {
    std::wstring cls;
    float height = 0.f, sideX = 0.f, sideY = 0.f, massKg = 0.f;
    float squat = 0.f;   // the smaller side of the footprint over the height: the higher, the less likely to topple
    int objectType = -1; // the root's collision channel
};

// The figure's or the prop's place and yaw at the last tick, to tell a change in this one.
struct Pose {
    FVector at{};
    float yaw = 0.f;
    bool has = false;
};

// One case's sums, from its set-down to the client's done line.
struct Sums {
    uint64_t t0 = 0, lastTickMs = 0, lastLineMs = 0;
    uint64_t rowOpenMs = 0, stillMs = 0, stretchMs = 0, longestMs = 0;
    uint64_t contactMs = 0;   // the figure against the prop with the row open
    uint64_t touchMs = 0, longestTouchMs = 0;   // the unbroken contact under way and the longest one, row open or not
    uint32_t awakeTicks = 0, awakeRead = 0;
    uint32_t ticks = 0, figureTicks = 0;
    uint32_t lineTicks = 0, lineFigureTicks = 0;
    float    linePropCm = 0.f, lineFigureCm = 0.f, lineFigureDeg = 0.f;
    float    nearestCm = 1.0e9f;
    float    feetCm = -1.0e9f, topFeetCm = -1.0e9f;   // the figure's feet above the prop's lowest point, last read and highest
    float    radiusCm = 0.f;
    bool     rowSeen = false;
    bool     anchored = false;   // a still stretch is under way
    FVector  anchor{};
    FRotator anchorRot{};
    Pose     prop, figure;
    // The press case's judge: the let-go's own row, what the drive's listener saw at its End, and the body after it.
    uint8_t  gen = 0;              // that row's generation, once it was seen
    uint64_t besideSince = 0;      // the body awake and the guest within reach, unbroken since (active_drive::NowMs)
    bool     ended = false;        // the End of that row was sent
    int      endAwake = -1;        // the body at that tick, and whether the guest was within reach
    bool     endBeside = false;
    uint64_t endMs = 0;
    FVector  endAt{};
    float    movedCm = 0.f, movedMaxCm = 0.f;   // the host's body from the End's pose
};

Step g_step = Step::WaitPeer;
bool g_armed = false;
int  g_slot = 0;
int  g_case = 0;
uint64_t g_stepMs = 0;
float g_maxStep = 0.f;             // this host's own pawn's step height, which the figure's matches
std::vector<Pick> g_picks;         // the candidate classes, best first
size_t g_pick = 0;                 // the one in use
ue_wrap::CachedObjRef g_prop;
ue_wrap::CachedObjRef g_propRoot;  // the prop's root component, for its velocity
DG::Settle g_rest;
FVector g_spot{};
uint32_t g_eid = 0;
bool g_held = false;               // a peer's hand had the prop at the last tick
Sums g_sums;
uint64_t g_clearOpenMs = 0;        // the row of the clear case, for the verdict's line

void Next(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}
bool Expired(uint64_t boundMs) { return ::GetTickCount64() - g_stepMs > boundMs; }

void* Puppet() { return coop::puppet_drive::Puppet(g_slot).GetActor(); }

float YawDelta(float a, float b) { return std::fabs(ue_wrap::NormalizeAxis(a - b)); }

bool TurnedPast(const FRotator& a, const FRotator& b) {
    return YawDelta(a.Pitch, b.Pitch) >= kStillDeg || YawDelta(a.Yaw, b.Yaw) >= kStillDeg || YawDelta(a.Roll, b.Roll) >= kStillDeg;
}

// The height of an actor's colliding bounds, their middle and their lowest point, and the sides of their footprint.
struct Extents {
    float height = 0.f, midZ = 0.f, bottomZ = 0.f, sideX = 0.f, sideY = 0.f;
};
bool ReadExtents(void* actor, Extents& out) {
    FVector centre{}, half{};
    if (!E::GetActorBounds(actor, /*onlyColliding=*/true, centre, half)) return false;
    out = {2.f * half.Z, centre.Z, centre.Z - half.Z, 2.f * half.X, 2.f * half.Y};
    return true;
}

// A character walks up onto a prop no taller than its step, so such a prop, or one that toppled to that, stops nobody.
bool Steppable(float height) { return height <= g_maxStep; }

// propData.ignoreInteractions, for which the use key refuses a prop. -1 until the struct's member resolves.
int32_t IgnoreUseOffset() {
    static int32_t s_off = -1;
    if (s_off < 0) {
        void* cls = R::FindClass(L"prop_C");
        void* st = cls ? R::PropertyInnerStruct(cls, L"propData") : nullptr;
        if (st) s_off = R::FindPropertyOffsetByPrefix(st, L"ignoreInteractions_");
    }
    return s_off;
}

// Whether the component collides physically (PhysicsOnly or QueryAndPhysics).
bool Physical(void* component) { return E::GetComponentCollisionEnabled(component) >= 2; }

// Whether the prop's root and the puppet's capsule stop each other: both collide physically and each blocks the other's
// channel.
bool Blocks(void* prop, void* capsule) {
    void* root = E::RootComponentOf(prop);
    const int propType = E::GetComponentCollisionObjectType(root), figureType = E::GetComponentCollisionObjectType(capsule);
    if (propType < 0 || figureType < 0 || !Physical(root) || !Physical(capsule)) return false;
    return E::GetCollisionResponseToChannel(root, static_cast<uint8_t>(figureType)) == kBlockResponse &&
           E::GetCollisionResponseToChannel(capsule, static_cast<uint8_t>(propType)) == kBlockResponse;
}

// Whether this live prop can be the drill's: heavy, so a player drags it and his capsule does not pass through it, its body
// simulating from a static mesh root, upright, within the limits, and blocking the puppet's capsule.
bool Usable(void* prop, void* capsule, Pick& out) {
    if (PR::IsStatic(prop) || PR::IsFrozen(prop) || !PR::IsHeavy(prop)) return false;
    ue_wrap::prop_gather::PropDataFlags flags{};
    if (!ue_wrap::prop_gather::ReadPropData(prop, flags) || !flags.heavy) return false;
    if (static_cast<const uint8_t*>(prop)[P::off::Aprop_propData + IgnoreUseOffset()] != 0) return false;
    if (!E::IsActorRootSimulatingPhysics(prop)) return false;
    void* mesh = PR::GetStaticMesh(prop);
    if (!mesh || E::RootComponentOf(prop) != mesh) return false;
    FRotator rot{};
    if (!E::TryGetActorRotation(prop, rot) || std::fabs(ue_wrap::NormalizeAxis(rot.Pitch)) > kUprightDeg ||
        std::fabs(ue_wrap::NormalizeAxis(rot.Roll)) > kUprightDeg)
        return false;
    Extents x{};
    if (!ReadExtents(prop, x) || x.height < g_maxStep + kOverStepCm || x.height > kTallestCm) return false;
    const float narrow = (std::min)(x.sideX, x.sideY), wide = (std::max)(x.sideX, x.sideY);
    if (narrow < kSideMinCm || wide > kSideMaxCm) return false;
    const float mass = E::GetActorRootMass(prop);
    if (mass <= 0.f || !Blocks(prop, capsule)) return false;   // a mass that did not read cannot be ordered
    out.height = x.height;
    out.sideX = x.sideX;
    out.sideY = x.sideY;
    out.massKg = mass;
    out.squat = narrow / x.height;
    out.objectType = E::GetComponentCollisionObjectType(mesh);
    return true;
}

// The live props of this world, by class: prop_C's descendants with a class of their own (prop_C itself takes its shape
// from a row name), the kerfur's prop form left out. The ATV is no prop_C, and a creature that walks is none either.
struct ClassProps {
    void* cls = nullptr;
    std::vector<void*> props;
};
struct Census {
    void* world = nullptr;
    void* base = nullptr;   // prop_C
    std::vector<ClassProps> classes;
};
struct Gather {
    void* world;
    std::vector<void*>* into;
};
void EachProp(void* ctx, void* obj, int32_t) {
    auto* g = static_cast<Gather*>(ctx);
    if (ue_wrap::world_identity::WorldOf(obj) == g->world) g->into->push_back(obj);   // not a class default object
}
void EachClass(void* ctx, void* cls, void*) {
    auto* c = static_cast<Census*>(ctx);
    if (cls == c->base || !PR::IsClassDescendantOfProp(cls) || coop::kerfur_entity::IsKerfurPropClass(cls)) return;
    ClassProps found{cls, {}};
    Gather g{c->world, &found.props};
    ue_wrap::object_index::ForEachInstance(cls, &EachProp, &g);
    if (!found.props.empty()) c->classes.push_back(std::move(found));
}

// One walk over the live props: every class with a usable instance, the lightest first, so that a guest can move it, then
// the squattest; each logged once.
void FindPicks(void* capsule) {
    Census census{ue_wrap::world_identity::CurrentWorld(), ue_wrap::object_index::ClassByName(L"prop_C"), {}};
    ue_wrap::object_index::ForEachClass(&EachClass, &census);
    g_picks.clear();
    for (const ClassProps& c : census.classes) {
        Pick pick;
        for (void* prop : c.props) {
            if (!Usable(prop, capsule, pick)) continue;
            pick.cls = R::ToString(R::NameOf(c.cls));
            g_picks.push_back(pick);
            break;
        }
    }
    std::stable_sort(g_picks.begin(), g_picks.end(), [](const Pick& a, const Pick& b) {
        return a.massKg != b.massKg ? a.massKg < b.massKg : a.squat > b.squat;
    });
    UE_LOGI("[SETDOWN-DRILL] [H] %zu of %zu live prop classes have an instance the drill can use (step height %.0f cm)",
            g_picks.size(), census.classes.size(), g_maxStep);
    for (size_t i = 0; i < g_picks.size() && i < kClassLines; ++i)
        UE_LOGI("[SETDOWN-DRILL] [H] candidate %zu '%ls': height %.0f cm, footprint %.0f x %.0f cm, mass %.1f kg, object "
                "type %d", i + 1, g_picks[i].cls.c_str(), g_picks[i].height, g_picks[i].sideX, g_picks[i].sideY,
                g_picks[i].massKg, g_picks[i].objectType);
}

void StepWaitPeer(coop::net::Session& s) {
    int slot = 0;
    for (int i = 1; i < coop::net::kMaxPeers && !slot; ++i)
        if (s.IsSlotWorldReady(i) && coop::prop_snapshot::IsBracketClosed(i) &&
            !coop::join_window_baseline::IsLateWindowOpen(i))
            slot = i;
    if (!slot) { Wait('H', "a client slot that is world-ready with its join window closed"); return; }
    g_slot = slot;
    void* puppet = Puppet();
    FVector at{};
    if (!puppet || !R::IsLive(puppet) || !E::TryGetActorLocation(puppet, at)) {
        Wait('H', "slot %d's puppet to spawn and its place to read", slot);
        return;
    }
    void* me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) { Wait('H', "this host's own pawn, for its step height and the ground traces"); return; }
    if (!ue_wrap::puppet::ReadCharacterMaxStepHeight(me, g_maxStep)) {
        Invalid('H', "this host's own step height could not be read");
        return;
    }
    if (IgnoreUseOffset() < 0) {
        Invalid('H', "the prop data's ignoreInteractions member does not resolve");
        return;
    }
    FindPicks(E::RootComponentOf(puppet));   // a character's root is its capsule
    if (g_picks.empty()) {
        Invalid('H', "no live heavy prop that blocks the puppet's capsule is taller than %.0f cm (step height %.0f + %.0f cm), "
                "at most %.0f cm, with a footprint of %.0f to %.0f cm a side", g_maxStep + kOverStepCm, g_maxStep, kOverStepCm,
                kTallestCm, kSideMinCm, kSideMaxCm);
        return;
    }
    Next(Step::Spawn);
}

// A fresh instance of the picked class, on open ground with no other instance of it near.
void StepSpawn() {
    const std::wstring& name = g_picks[g_pick].cls;
    void* me = coop::players::Registry::Get().Local();
    void* puppet = Puppet();
    FVector at{};
    if (!me || !R::IsLive(me) || !puppet || !R::IsLive(puppet) || !E::TryGetActorLocation(puppet, at)) {
        Wait('H', "this host's pawn and slot %d's puppet, for the spawn", g_slot);
        if (Expired(kBindBoundMs)) Invalid('H', "the pawn and the puppet could not be read for the spawn");
        return;
    }
    if (!DG::FindSpot(me, at, kHalfCm, name.c_str(), kCrowdCm, "SETDOWN-DRILL", g_spot)) {
        Invalid('H', "no level open ground with a clear footprint and no '%ls' within %.0f cm", name.c_str(), kCrowdCm);
        return;
    }
    const FVector at0{g_spot.X, g_spot.Y, g_spot.Z + kLiftCm};
    void* cls = ue_wrap::object_index::ClassByName(name.c_str());
    void* prop = cls ? E::SpawnActor(cls, at0) : nullptr;
    if (!prop) { Invalid('H', "the '%ls' did not spawn (class %p)", name.c_str(), cls); return; }
    g_prop.Set(prop);
    UE_LOGI("[SETDOWN-DRILL] [H] spawned a '%ls' (actor %p) at (%.0f, %.0f, %.0f) on open ground whose floor is (%.0f, %.0f, "
            "%.0f), %.0f cm from slot %d's puppet", name.c_str(), prop, at0.X, at0.Y, at0.Z, g_spot.X, g_spot.Y, g_spot.Z,
            DG::Dist(g_spot, at), g_slot);
    DG::Restart(g_rest);
    Next(Step::Bind);
}

// At rest the instance is judged again: one that lies lower than a step, or does not block the puppet's capsule, goes, and
// the next class is tried.
void StepBind() {
    void* prop = g_prop.Get();
    if (!prop) { Invalid('H', "the prop died before it rested"); return; }
    const uint32_t eid = static_cast<uint32_t>(coop::prop_element_tracker::GetPropElementIdForActor(prop));
    const bool bound = eid != static_cast<uint32_t>(coop::element::kInvalidId);
    FVector at{};
    const bool read = E::TryGetActorLocation(prop, at);
    const bool quiet = DG::Quiet(prop);
    const bool stable = read && DG::Stable(g_rest, at, quiet);
    if (!(bound && stable)) {
        Wait('H', "the prop's element id (%d) and rest (quiet %d, still %d)", bound ? 1 : 0, quiet ? 1 : 0, stable ? 1 : 0);
        if (Expired(kBindBoundMs))
            Invalid('H', "the prop never bound and rested (bound %d, quiet %d, still %d)", bound ? 1 : 0, quiet ? 1 : 0,
                    stable ? 1 : 0);
        return;
    }
    const std::wstring& name = g_picks[g_pick].cls;
    Extents x{};
    if (!ReadExtents(prop, x)) { Invalid('H', "the '%ls' could not be measured at rest", name.c_str()); return; }
    void* puppet = Puppet();
    if (!puppet || !R::IsLive(puppet)) {
        Invalid('H', "slot %d's puppet was gone when the '%ls' rested", g_slot, name.c_str());
        return;
    }
    const bool toppled = Steppable(x.height), blocks = Blocks(prop, E::RootComponentOf(puppet));
    if (toppled || !blocks) {
        UE_LOGI("[SETDOWN-DRILL] [H] the '%ls' rests %.0f cm tall (toppled %d) and blocks the puppet's capsule %d: destroyed",
                name.c_str(), x.height, toppled ? 1 : 0, blocks ? 1 : 0);
        E::DestroyActor(prop);
        g_prop.Reset();
        if (++g_pick >= (std::min)(g_picks.size(), kClassTries)) {
            Invalid('H', "every class tried (%zu) toppled to the step height or did not block the puppet's capsule", g_pick);
            return;
        }
        Next(Step::Spawn);
        return;
    }
    g_eid = eid;
    std::string cls;
    for (const wchar_t c : name) cls.push_back(static_cast<char>(c));
    char spot[96];
    std::snprintf(spot, sizeof(spot), "%.0f %.0f %.0f ", g_spot.X, g_spot.Y, g_spot.Z);
    DC::Say(ReadyPrefix() + spot + cls);
    UE_LOGI("[SETDOWN-DRILL] [H] READY: the '%ls' (eid %u) rests at (%.1f, %.1f, %.1f), %.0f cm tall", name.c_str(), g_eid,
            at.X, at.Y, at.Z, x.height);
    Next(HeldCase() ? Step::Held : Step::WaitDrop);
}

// A case begins at the tick the prop leaves a hand: the sums start there.
void BeginSample() {
    g_sums = Sums{};
    g_sums.t0 = g_sums.lastTickMs = g_sums.lastLineMs = ::GetTickCount64();
    UE_LOGI("[SETDOWN-DRILL] [H] case %s: the hand let the prop go", CaseName(g_case));
    Next(Step::Sample);
}

void StepWaitDrop() {
    void* prop = g_prop.Get();
    if (!prop) { Invalid('H', "the prop died before case %s", CaseName(g_case)); return; }
    const bool held = coop::prop_drive_host::InAHand(prop);
    if (g_held && !held) {
        g_held = false;
        BeginSample();
        return;
    }
    g_held = held;
    Wait('H', "the client's set-down of case %s (in a hand %d)", CaseName(g_case), held ? 1 : 0);
    if (Expired(kStepBoundMs)) Invalid('H', "the client's set-down of case %s never came", CaseName(g_case));
}

// The guest's figure, standing, within the push's reach of a prop at `at`.
bool GuestBeside(const FVector& at) {
    coop::RemotePlayer& guest = coop::puppet_drive::Puppet(g_slot);
    FVector p{};
    return guest.valid() && guest.HasPose() && !guest.IsRagdollDisplayed() &&
           PL::Registry::Get().LifeOf(static_cast<uint8_t>(g_slot)) == PL::PuppetLife::Alive &&
           E::TryGetActorLocation(guest.GetActor(), p) && DG::Dist(p, at) <= kReachCm;
}

// The drive's End listener: it runs inside the host's tick, at the very tick the End is sent.
void OnEnd(uint32_t eid, uint32_t gen) {
    if (g_step != Step::Sample || eid != g_eid || !g_sums.gen || gen != g_sums.gen || g_sums.ended) return;
    void* prop = g_prop.Get();
    if (!prop || PD::InAHand(prop) || !E::TryGetActorLocation(prop, g_sums.endAt)) return;
    g_sums.ended = true;
    g_sums.endAwake = E::ReadActorRootBodyAwake(prop);
    g_sums.endBeside = GuestBeside(g_sums.endAt);
    g_sums.endMs = ::GetTickCount64();
}

void SayLine(void* prop, uint64_t now, bool rowOpen, unsigned gen, int awake, float nearest) {
    FVector lin{};
    const bool haveVel = E::GetActorRootLinearVelocity(g_propRoot, prop, lin);
    const float speed = haveVel ? std::sqrt(lin.X * lin.X + lin.Y * lin.Y + lin.Z * lin.Z) : -1.f;
    UE_LOGI("[SETDOWN-DRILL] [H] case %s t=%llu ms: row open %d gen %u syncer %u, body awake %d, speed %.1f cm/s, prop moved "
            "%.3f cm, figure %.1f cm from the prop, its feet %.1f cm above the prop's lowest point, contact with the row open "
            "%llu ms, longest unbroken contact %llu ms, figure moved %.3f cm and turned %.3f deg, moved or turned in %u of %u "
            "frames", CaseName(g_case),
            static_cast<unsigned long long>(now - g_sums.t0), rowOpen ? 1 : 0, gen,
            static_cast<unsigned>(coop::prop_drive_host::ClientSyncerOf(g_eid)), awake, speed, g_sums.linePropCm, nearest,
            g_sums.feetCm, static_cast<unsigned long long>(g_sums.contactMs),
            static_cast<unsigned long long>(g_sums.longestTouchMs), g_sums.lineFigureCm, g_sums.lineFigureDeg,
            g_sums.lineFigureTicks, g_sums.lineTicks);
    g_sums.lastLineMs = now;
    g_sums.linePropCm = g_sums.lineFigureCm = g_sums.lineFigureDeg = 0.f;
    g_sums.lineTicks = g_sums.lineFigureTicks = 0;
}

// One tick of a case: the row, the body, the prop and the figure, summed; a line when due.
bool SampleTick(void* prop) {
    const uint64_t now = ::GetTickCount64();
    const uint64_t dt = now - g_sums.lastTickMs;
    g_sums.lastTickMs = now;
    FVector at{};
    FRotator rot{};
    Extents x{};
    if (!E::TryGetActorLocation(prop, at) || !E::TryGetActorRotation(prop, rot) || !ReadExtents(prop, x)) {
        Invalid('H', "the prop's pose or bounds could not be read in case %s", CaseName(g_case));
        return false;
    }
    const auto ctx = coop::prop_drive_host::ContextOf(prop, g_eid);
    const int awake = E::ReadActorRootBodyAwake(prop);
    ++g_sums.ticks;
    ++g_sums.lineTicks;
    if (awake >= 0) {
        ++g_sums.awakeRead;
        if (awake > 0) ++g_sums.awakeTicks;
    }
    if (ctx.open) {
        g_sums.rowSeen = true;
        g_sums.rowOpenMs += dt;
    }
    // The prop stands still under an open row while it stays by the pose its stretch began at; a move or a closed row ends it.
    if (ctx.open && g_sums.anchored && DG::Dist(at, g_sums.anchor) < kStillCm && !TurnedPast(rot, g_sums.anchorRot)) {
        g_sums.stillMs += dt;
        g_sums.stretchMs += dt;
        g_sums.longestMs = (std::max)(g_sums.longestMs, g_sums.stretchMs);
    } else {
        g_sums.anchored = ctx.open;
        g_sums.anchor = at;
        g_sums.anchorRot = rot;
        g_sums.stretchMs = 0;
    }
    if (g_sums.prop.has) g_sums.linePropCm += DG::Dist(at, g_sums.prop.at);
    g_sums.prop = {at, rot.Yaw, true};

    float nearest = -1.f;
    void* puppet = Puppet();
    FVector p{};
    FRotator pr{};
    if (puppet && R::IsLive(puppet) && E::TryGetActorLocation(puppet, p) && E::TryGetActorRotation(puppet, pr)) {
        g_sums.radiusCm = E::GetActorCharacterRadius(puppet);
        const float half = E::GetActorCharacterHalfHeight(puppet);
        nearest = DistanceAtPropHeight(puppet, prop, x.midZ);
        if (nearest >= 0.f) g_sums.nearestCm = (std::min)(g_sums.nearestCm, nearest);
        g_sums.feetCm = p.Z - half - x.bottomZ;
        g_sums.topFeetCm = (std::max)(g_sums.topFeetCm, g_sums.feetCm);
        if (g_sums.figure.has) {
            const float moved = DG::Dist(p, g_sums.figure.at), turned = YawDelta(pr.Yaw, g_sums.figure.yaw);
            g_sums.lineFigureCm += moved;
            g_sums.lineFigureDeg += turned;
            if (moved > 0.f || turned > 0.f) {
                ++g_sums.figureTicks;
                ++g_sums.lineFigureTicks;
            }
        }
        g_sums.figure = {p, pr.Yaw, true};
    }
    // Contact, unbroken or with the row open: a tick with no read of the figure breaks the stretch.
    if (nearest >= 0.f && nearest <= g_sums.radiusCm + kNearCm) {
        g_sums.touchMs += dt;
        g_sums.longestTouchMs = (std::max)(g_sums.longestTouchMs, g_sums.touchMs);
        if (ctx.open) g_sums.contactMs += dt;
    } else {
        g_sums.touchMs = 0;
    }
    if (now - g_sums.lastLineMs >= kLineMs) SayLine(prop, now, ctx.open, ctx.gen, awake, nearest);
    return true;
}

// One line per case: what was summed, what the client said of it and what was judged.
void Summary(const char* said, const char* judged) {
    const float awakeShare = g_sums.awakeRead ? static_cast<float>(g_sums.awakeTicks) / g_sums.awakeRead : 0.f;
    UE_LOGI("[SETDOWN-DRILL] [H] case %s SUMMARY (%s; client: %s): row open %llu ms, still with the row open %llu ms, "
            "longest still stretch %llu ms, body awake %.2f of %u frames, figure nearest %.1f cm (capsule radius %.1f cm), "
            "contact with the row open %llu ms, longest unbroken contact %llu ms, feet at most %.1f cm above the prop's lowest "
            "point, figure moved or turned in %u of %u frames", CaseName(g_case), judged, said,
            static_cast<unsigned long long>(g_sums.rowOpenMs),
            static_cast<unsigned long long>(g_sums.stillMs), static_cast<unsigned long long>(g_sums.longestMs), awakeShare,
            g_sums.awakeRead, g_sums.nearestCm, g_sums.radiusCm, static_cast<unsigned long long>(g_sums.contactMs),
            static_cast<unsigned long long>(g_sums.longestTouchMs), g_sums.topFeetCm, g_sums.figureTicks, g_sums.ticks);
}

// The clear case is measured only: the client said it is over.
void EndClear(const std::string& said) {
    Summary(said.c_str(), "measured");
    if (!DC::SeenHas(CaseLine(g_case))) {
        Invalid('H', "the client's case line of case %s was never seen: the let-go sampled was not its set-down",
                CaseName(g_case));
        return;
    }
    if (!g_sums.rowSeen) {
        Invalid('H', "the set-down of case %s opened no row", CaseName(g_case));
        return;
    }
    g_clearOpenMs = g_sums.rowOpenMs;
    ++g_case;
    g_held = false;
    Next(Step::WaitDrop);
}

// The press case's row, every tick until a verdict: the let-go's own, the host's and coasting.
void JudgePress(void* prop) {
    if (!g_sums.gen) {
        PD::CoastCause cause{};
        if (PD::OpenCoastCause(g_eid, cause) && cause == PD::CoastCause::LetGo) g_sums.gen = PD::ContextOf(prop, g_eid).gen;
        if (!g_sums.gen) return;
    }
    const auto ctx = PD::ContextOf(prop, g_eid);
    const unsigned syncer = PD::ClientSyncerOf(g_eid);
    if (!ctx.open || ctx.gen != g_sums.gen || syncer != 0) {
        Invalid('H', "in case press the let-go's row was taken over with no End: generation %u to %u, syncer %u, open %d",
                static_cast<unsigned>(g_sums.gen), static_cast<unsigned>(ctx.gen), syncer, ctx.open ? 1 : 0);
        return;
    }
    const int awake = E::ReadActorRootBodyAwake(prop);
    if (awake == 0) {
        Invalid('H', "in case press the body slept first, the let-go's row still open");
        return;
    }
    FVector at{};
    const uint64_t now = coop::active_drive::NowMs();
    if (awake != 1 || !E::TryGetActorLocation(prop, at) || !GuestBeside(at)) {
        g_sums.besideSince = 0;
        return;
    }
    if (!g_sums.besideSince) g_sums.besideSince = now;
    const uint64_t rest = PD::CoastRestSince(g_eid);
    if (!rest || now - (std::max)(g_sums.besideSince, rest) < kOpenBoundMs) return;
    Summary("no done line yet", "FAIL: the row stays open beside the guest");
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Fail,
                           "case press: the let-go's row stayed open %llu ms on its own rest clock with the body awake and the "
                           "guest within reach", static_cast<unsigned long long>(now - rest));
    PD::SetEndListener(nullptr);
    Next(Step::Done);
}

// The listener saw the End of the let-go's row: it passes only with the body awake then, and the guest is told to stand.
void JudgeEnd() {
    if (g_sums.endAwake != 1) {
        Invalid('H', g_sums.endAwake == 0 ? "in case press the body slept first: the let-go's row ended with it asleep"
                                          : "in case press the body's sleep could not be read at the End");
        return;
    }
    if (!DC::SeenHas(CaseLine(g_case))) {
        Invalid('H', "the client's case line of case press was never seen: the let-go sampled was not its set-down");
        return;
    }
    UE_LOGI("[SETDOWN-DRILL] [H] case press: the let-go's row ended %llu ms after the set-down with the body awake, the guest "
            "within reach %d", static_cast<unsigned long long>(g_sums.endMs - g_sums.t0), g_sums.endBeside ? 1 : 0);
    DC::Say(StandLine());
    Next(Step::Measure);
}

// After the End: how far the host's body goes from the End's pose under the guest's standing figure, until it sleeps, the
// guest's own row opens or the client's done line comes. The verdict is PASS whatever this reads.
void StepMeasure() {
    void* prop = g_prop.Get();
    FVector at{};
    std::string said = "no done line yet";
    const char* how = nullptr;
    if (!prop || !E::TryGetActorLocation(prop, at)) {
        how = "the prop could not be read";
    } else if (PD::ClientSyncerOf(g_eid) != 0) {
        how = "the guest's own row opened";
    } else {
        g_sums.movedCm = DG::Dist(at, g_sums.endAt);
        g_sums.movedMaxCm = (std::max)(g_sums.movedMaxCm, g_sums.movedCm);
        if (E::ReadActorRootBodyAwake(prop) == 0) how = "the host's body slept";
        else if (DC::SeenRestOf(DonePrefix(g_case), &said)) how = "the client's done line came first";
    }
    if (!how) {
        Wait('H', "the host's body to sleep, the guest's own row or the done line, after the End of case press");
        if (Expired(kDoneBoundMs)) Invalid('H', "after the End of case press no sleep, guest's row or done line ever came");
        return;
    }
    char judged[200];
    std::snprintf(judged, sizeof(judged), "PASS; after the End %s, %llu ms on; the host's body %.1f cm from the End's pose, "
                  "%.1f cm at most", how, static_cast<unsigned long long>(::GetTickCount64() - g_sums.endMs), g_sums.movedCm,
                  g_sums.movedMaxCm);
    Summary(said.c_str(), judged);
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Pass,
                           "press: the let-go's row ended with the body awake; %s; clear: row open %llu ms", judged,
                           static_cast<unsigned long long>(g_clearOpenMs));
    UE_LOGI("[SETDOWN-DRILL] [H] DONE");
    PD::SetEndListener(nullptr);
    Next(Step::Done);
}

void StepSample() {
    void* prop = g_prop.Get();
    if (!prop) { Invalid('H', "the prop died in case %s", CaseName(g_case)); return; }
    // Back in a hand before the case was over: that was no set-down, and the case waits for it again.
    if (PD::InAHand(prop)) {
        UE_LOGI("[SETDOWN-DRILL] [H] case %s: the prop is in a hand again, the sample is dropped", CaseName(g_case));
        g_held = true;
        Next(Step::WaitDrop);
        return;
    }
    const bool press = static_cast<Case>(g_case) == Case::Press;
    if (press && g_sums.ended) {
        JudgeEnd();
        return;
    }
    // A case is at most the cap long: what comes while its done line is still on the way is not summed.
    if (::GetTickCount64() - g_sums.t0 <= kCaseCapMs && !SampleTick(prop)) return;
    if (press) {
        JudgePress(prop);
        if (g_step != Step::Sample || Over()) return;
    }
    std::string rest;
    if (DC::SeenRestOf(DonePrefix(g_case), &rest)) {
        if (!press) {
            EndClear(rest);
            return;
        }
        Summary(rest.c_str(), "INVALID: the client's done line came first");
        Invalid('H', "the client's done line of case press came before a verdict (the let-go's row seen %d)",
                g_sums.gen ? 1 : 0);
        return;
    }
    if (Expired(kDoneBoundMs)) Invalid('H', "the client's done line of case %s never came", CaseName(g_case));
}

}  // namespace

void Tick(coop::net::Session& s) {
    if (!g_armed) {
        // The first Seen* read starts the chat history: a line said before the first read is not in it.
        g_armed = true;
        PD::SetEndListener(&OnEnd);
        DC::SeenHas(CaseLine(0));
        UE_LOGI("[SETDOWN-DRILL] [H] started: the host's half is running and reading the chat history");
    }
    switch (g_step) {
    case Step::WaitPeer: StepWaitPeer(s); return;
    case Step::Spawn: StepSpawn(); return;
    case Step::Bind: StepBind(); return;
    case Step::WaitDrop: StepWaitDrop(); return;
    case Step::Sample: StepSample(); return;
    case Step::Measure: StepMeasure(); return;
    case Step::Held:
        if (held::Tick(g_prop.Get(), g_slot)) {
            PD::SetEndListener(nullptr);
            Next(Step::Done);
        }
        return;
    case Step::Done: return;
    }
}

void Reset() {
    if (g_armed) PD::SetEndListener(nullptr);   // never another drill's listener
    g_step = Step::WaitPeer;
    g_armed = false;
    g_slot = 0;
    g_case = 0;
    g_maxStep = 0.f;
    g_picks.clear();
    g_pick = 0;
    g_prop.Reset();
    g_propRoot.Reset();
    DG::Restart(g_rest);
    g_eid = 0;
    g_held = false;
    g_sums = Sums{};
    g_clearOpenMs = 0;
    held::Reset();
}

}  // namespace coop::dev::setdown_drill::detail::host
