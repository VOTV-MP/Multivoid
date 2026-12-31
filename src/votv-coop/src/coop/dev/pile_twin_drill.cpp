// coop/dev/pile_twin_drill.cpp -- see coop/dev/pile_twin_drill.h.

#include "coop/dev/pile_twin_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_props.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/pile_spawn_bind.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/remote_prop.h"  // the eid a use press reads off a bound pile
#include "coop/props/save_time_retire_util.h"  // kExactMatchR2Cm, kTwinR2Cm and the red's switch
#include "coop/props/trash_channel.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdio>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::pile_twin_drill {
namespace {

namespace D  = coop::director;
namespace DM = coop::dev::drill_marker;
namespace DP = coop::dev::drill_props;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace SR = coop::save_time_retire_util;
namespace V  = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kTag = "pile-twin";
constexpr const char* kSignal = "pile-twin-staged";
constexpr const wchar_t* kPilePath = L"/Game/objects/actorChipPile.actorChipPile_C";
constexpr float kApartCm = 0.3f;    // under the 1 cm the bind matches by, over the millimetre that tells the two apart
constexpr float kIsolateCm = 30.f;  // no other trash this close to the laid pair
constexpr int kSettleTicks = 30;    // behind an ordered destroy, before what is left is counted
constexpr int kLayEveryTicks = 60;  // a lay attempt walks the objects, so not every tick
constexpr float kReachCm = 150.f;   // the walk to the second pile ends this near it
constexpr int kWalkDeadlineS = 120;
constexpr uint64_t kTakeBoundMs = 60000;   // a failure bound only: the take ends on the carry the host confirms

// The words of the two peers: the word in the top byte, its value below it.
enum class Word : uint32_t { None, ClientCleaned, HostCleaned, ClientCount };

struct Spot {
    uint32_t eid = 0;
    FVector at{};
};

enum class HStep : uint8_t { Lay, Laid, AwaitClient, Clean, AwaitCount, Done };
enum class CStep : uint8_t { Sweep, Clean, Walk, Take, AwaitHost, Count, Done };

bool g_tried = false;               // peer_signal::Begin ran
HStep g_h = HStep::Lay;
CStep g_c = CStep::Sweep;
ue_wrap::CachedObjRef g_laid[2];    // HOST: the pair it laid
Spot g_spot[2];
bool g_judged = false;              // CLIENT: both bound to their own elements
bool g_swept = false;               // CLIENT: the sweep has run
int g_ticks = 0;
uint32_t g_read = 0;                // markers of this peer's inbox taken so far
std::shared_ptr<D::BackgroundWalk> g_walk;   // CLIENT: to the second pile
uint64_t g_sentMs = 0;              // CLIENT: when the take was asked

bool Armed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::pile_twin_drill);
    return on;
}

float Dist2(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz;
}

void Invalid(const char* why) {
    V::Say(kTag, V::Outcome::Invalid, "%s", why);
    g_h = HStep::Done;
    g_c = CStep::Done;
}

void Send(coop::net::Session& s, Word w, uint32_t value) {
    DM::Send(s, DM::Tag::kPileTwin, (static_cast<uint32_t>(w) << 24) | (value & 0xFFFFFF));
}

bool Take(Word& w, uint32_t& value) {
    if (DM::Count(DM::Tag::kPileTwin) <= g_read) return false;
    const uint32_t t = DM::TokenAt(DM::Tag::kPileTwin, g_read++);
    w = static_cast<Word>(t >> 24);
    value = t & 0xFFFFFF;
    return true;
}

// The chip piles within 1 cm of either of the pair's spots. A clump the take put in a hand is none of them.
int Left(const std::vector<void*>& natives) {
    int n = 0;
    for (void* a : natives) {
        FVector p{};
        if (!ue_wrap::prop::IsChipPile(a) || !E::TryGetActorLocation(a, p)) continue;
        if (Dist2(p, g_spot[0].at) <= SR::kExactMatchR2Cm || Dist2(p, g_spot[1].at) <= SR::kExactMatchR2Cm) ++n;
    }
    return n;
}

int LeftNow() {
    std::vector<void*> natives;
    coop::pile_spawn_bind::CollectLiveTrashNatives(natives);
    return Left(natives);
}

// The actor within a millimetre of spot `i`, preferring the one bound to that spot's element; `bound` says it is.
void* NativeOf(const std::vector<void*>& natives, int i, bool& bound) {
    void* closest = nullptr;
    bound = false;
    for (void* a : natives) {
        FVector p{};
        if (!E::TryGetActorLocation(a, p) || Dist2(p, g_spot[i].at) > SR::kTwinR2Cm) continue;
        closest = a;
        if (coop::prop_element_tracker::IsBoundMirrorNative(a) &&
            EL::Registry::Get().EidForActor(a) == static_cast<EL::ElementId>(g_spot[i].eid)) {
            bound = true;
            return a;
        }
    }
    return closest;
}

// Whether a chip pile lies within a millimetre of spot `i`.
bool PileOn(const std::vector<void*>& natives, int i) {
    for (void* a : natives) {
        FVector p{};
        if (ue_wrap::prop::IsChipPile(a) && E::TryGetActorLocation(a, p) && Dist2(p, g_spot[i].at) <= SR::kTwinR2Cm)
            return true;
    }
    return false;
}

// ---- HOST ---------------------------------------------------------------------------------------

// Lays the pair on a floor beside the player, where no other trash stands. False while no such spot answers.
bool LayPair(void* player) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kPilePath);
    FVector from{};
    if (!cls || !E::TryGetActorLocation(player, from)) return false;
    std::vector<void*> natives;
    coop::pile_spawn_bind::CollectLiveTrashNatives(natives);
    const float offs[][2] = {{200.f, 0.f}, {0.f, 200.f}, {-200.f, 0.f}, {0.f, -200.f}, {300.f, 300.f}};
    for (const auto& o : offs) {
        FVector at{from.X + o[0], from.Y + o[1], 0.f};
        float floorZ = 0.f;
        if (!DP::FloorAt(player, at.X, at.Y, from.Z + 100.f, 400.f, 20.f, &floorZ)) continue;
        at.Z = floorZ;
        bool alone = true;
        for (void* a : natives) {
            FVector p{};
            if (E::TryGetActorLocation(a, p) && Dist2(p, at) < kIsolateCm * kIsolateCm) { alone = false; break; }
        }
        if (!alone) continue;
        const FVector beside{at.X + kApartCm, at.Y, at.Z};
        void* const pair[2] = {E::SpawnActor(cls, at), E::SpawnActor(cls, beside)};
        if (!pair[0] || !pair[1]) {
            Invalid("the host could not spawn the two chip piles");
            return true;
        }
        for (int i = 0; i < 2; ++i) {
            // A pile born outside the grab and the broom has no identity at its birth: the host enrols it.
            coop::prop_element_tracker::MarkPropElement(pair[i], std::wstring(), R::ClassNameOf(pair[i]),
                                                        coop::prop_element_tracker::EnrollSource::kExpressSeam);
            g_laid[i].Set(pair[i]);
        }
        UE_LOGI("pile-twin: host laid two chip piles %.1f cm apart at (%.1f,%.1f,%.1f)", kApartCm, at.X, at.Y, at.Z);
        g_h = HStep::Laid;
        return true;
    }
    return false;
}

void HostTick(coop::net::Session& s) {
    Word w = Word::None;
    uint32_t value = 0;
    switch (g_h) {
    case HStep::Lay: {
        void* const me = coop::players::Registry::Get().Local();
        if (g_ticks++ % kLayEveryTicks == 0 && me) LayPair(me);   // the dev lanes tick with a world up only
        return;
    }
    case HStep::Laid:   // NoteCaptured moves on
    case HStep::Done:
        return;
    case HStep::AwaitClient:
        if (!Take(w, value) || w != Word::ClientCleaned) return;
        g_ticks = 0;
        g_h = HStep::Clean;
        return;
    case HStep::Clean: {
        if (++g_ticks < kSettleTicks) return;
        // The joiner took the pile its second copy names: the host's second must be the one gone.
        std::vector<void*> natives;
        coop::pile_spawn_bind::CollectLiveTrashNatives(natives);
        const bool firstLies = PileOn(natives, 0), secondLies = PileOn(natives, 1);
        void* const first = g_laid[0].Get();
        if (!firstLies || secondLies || !first) {
            V::Say(kTag, V::Outcome::Fail, "the joiner's take of its second pile left the host's first %s, second %s",
                   firstLies ? "lying" : "gone", secondLies ? "lying" : "gone");
            g_h = HStep::Done;
            return;
        }
        E::DestroyActor(first);
        Send(s, Word::HostCleaned, 0);
        g_h = HStep::AwaitCount;
        return;
    }
    case HStep::AwaitCount: {
        if (!Take(w, value) || w != Word::ClientCount) return;
        const int here = LeftNow();
        if (here == 0 && value == 0)
            V::Say(kTag, V::Outcome::Pass, "each pile was bound to its own element and none is left on either peer");
        else
            V::Say(kTag, V::Outcome::Fail, "%d left on the host and %u on the joiner after each cleaned one", here, value);
        g_h = HStep::Done;
        return;
    }
    }
}

// ---- CLIENT -------------------------------------------------------------------------------------

void ClientTick(coop::net::Session& s) {
    Word w = Word::None;
    uint32_t value = 0;
    switch (g_c) {
    case CStep::Sweep:
        if (!g_judged || !g_swept) return;
        g_ticks = 0;
        g_c = CStep::Clean;
        return;
    case CStep::Clean: {
        if (++g_ticks < kSettleTicks) return;
        std::vector<void*> natives;
        coop::pile_spawn_bind::CollectLiveTrashNatives(natives);
        bool bound = false;
        void* const second = NativeOf(natives, 1, bound);
        if (!second || !bound) return Invalid("the client's bound second pile was gone before it cleaned it");
        g_walk = D::StartBackgroundWalk(g_spot[1].at, kReachCm, kWalkDeadlineS);
        g_c = CStep::Walk;
        return;
    }
    case CStep::Walk: {
        const int state = g_walk ? g_walk->state.load() : 2;
        if (state == 0) return;
        if (state == 2) return Invalid("the walk to the second pile did not arrive");
        std::vector<void*> natives;
        coop::pile_spawn_bind::CollectLiveTrashNatives(natives);
        bool bound = false;
        void* const second = NativeOf(natives, 1, bound);
        const EL::ElementId eid = second && bound ? coop::remote_prop::ResolveMirrorEidByActor(second) : EL::kInvalidId;
        if (eid == EL::kInvalidId) return Invalid("the client's bound second pile was gone before it took it");
        // What a use press on this copy sends (trash_use_intercept): the host takes the pile into the guest's hand. The
        // two lie too close for an aim to choose between them.
        coop::trash_channel::SendGrabIntent(s, static_cast<uint32_t>(eid));
        g_sentMs = ::GetTickCount64();
        g_c = CStep::Take;
        return;
    }
    case CStep::Take:
        if (coop::trash_channel::ClientCarryEid() != static_cast<EL::ElementId>(g_spot[1].eid)) {
            if (::GetTickCount64() - g_sentMs > kTakeBoundMs)
                Invalid("the host did not give the joiner its second pile (see the [GRAB-INTENT] lines)");
            return;
        }
        Send(s, Word::ClientCleaned, 0);
        g_c = CStep::AwaitHost;
        return;
    case CStep::AwaitHost:
        if (!Take(w, value) || w != Word::HostCleaned) return;
        g_ticks = 0;
        g_c = CStep::Count;
        return;
    case CStep::Count: {
        if (++g_ticks < kSettleTicks) return;
        const int left = LeftNow();
        Send(s, Word::ClientCount, static_cast<uint32_t>(left));
        if (left != 0) V::Say(kTag, V::Outcome::Fail, "%d chip piles are left on the joiner's spots", left);
        UE_LOGI("pile-twin: client counts %d left after the two cleanings", left);
        g_c = CStep::Done;
        return;
    }
    case CStep::Done:
        return;
    }
}

}  // namespace

void Init() {
    if (!Armed() || g_tried) return;
    g_tried = true;
    SR::g_twinRuleOff = coop::config::ResolveFlag(::coop::config_registry::rows::pile_twin_red);
    if (!PS::Begin(kTag)) {   // Begin said INVALID itself
        g_h = HStep::Done;
        g_c = CStep::Done;
    }
}

void Tick(coop::net::Session* s) {
    if (!Armed() || !s || !s->running()) return;
    DM::Enable();
    if (s->role() == coop::net::Role::Host) HostTick(*s);
    else if (s->connected()) ClientTick(*s);
}

void OnDisconnect() {
    if (!Armed()) return;
    if (g_walk && g_walk->state.load() == 0) D::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_c = CStep::Sweep;
    g_judged = g_swept = false;
    g_read = 0;
}

void NoteCaptured(int peerSlot) {
    if (!Armed() || !g_tried || g_h == HStep::Done || g_h > HStep::Laid) return;
    if (g_h == HStep::Lay) return Invalid("the joiner's world was cut before the host had laid the two piles");
    Spot spot[2];
    for (int i = 0; i < 2; ++i) {
        void* const a = g_laid[i].Get();
        if (!a || !E::TryGetActorLocation(a, spot[i].at)) return Invalid("a laid pile was gone at the cut");
        const EL::ElementId eid = EL::Registry::Get().EidForActor(a);
        if (eid == EL::kInvalidId) return Invalid("a laid pile had no element id at the cut");
        spot[i].eid = static_cast<uint32_t>(eid);
    }
    const float d2 = Dist2(spot[0].at, spot[1].at);
    if (d2 <= SR::kTwinR2Cm || d2 >= SR::kExactMatchR2Cm)
        return Invalid("the two piles did not stay between a millimetre and a centimetre apart");
    char text[256];
    std::snprintf(text, sizeof(text), "%u %.4f %.4f %.4f %u %.4f %.4f %.4f", spot[0].eid, spot[0].at.X, spot[0].at.Y,
                  spot[0].at.Z, spot[1].eid, spot[1].at.X, spot[1].at.Y, spot[1].at.Z);
    g_spot[0] = spot[0];
    g_spot[1] = spot[1];
    PS::Mark(kSignal, text);
    UE_LOGI("pile-twin: STAGED slot=%d '%s'", peerSlot, text);
    g_h = HStep::AwaitClient;
}

void NoteSweepBegin() {
    if (!Armed() || g_c != CStep::Sweep || g_judged) return;
    std::string text;
    const bool peeked = g_tried && PS::Peek(kSignal, text);
    std::istringstream in(text);
    if (!peeked || !(in >> g_spot[0].eid >> g_spot[0].at.X >> g_spot[0].at.Y >> g_spot[0].at.Z >> g_spot[1].eid >>
                     g_spot[1].at.X >> g_spot[1].at.Y >> g_spot[1].at.Z))
        return Invalid("no staging signal from the host when the sweep began");
    std::vector<void*> natives;
    coop::pile_spawn_bind::CollectLiveTrashNatives(natives);
    bool boundA = false, boundB = false;
    void* const a = NativeOf(natives, 0, boundA);
    void* const b = NativeOf(natives, 1, boundB);
    if (!a || !b) return Invalid("the joiner's world holds no pile at one of the two spots");
    const int here = Left(natives);
    if (!boundA || !boundB || here != 2) {
        V::Say(kTag, V::Outcome::Fail, "the joiner bound %d of the two piles (%d chip piles on the spots)",
               (boundA ? 1 : 0) + (boundB ? 1 : 0), here);
        g_c = CStep::Done;
        return;
    }
    g_judged = true;
    UE_LOGI("pile-twin: client bound each of the two piles to its own element (%u and %u)", g_spot[0].eid,
            g_spot[1].eid);
}

void NoteNoSweep() {
    if (!Armed() || g_c != CStep::Sweep) return;
    Invalid("the join sweep never ran, so the bindings were not judged");
}

void NoteSweepDone() {
    if (!Armed()) return;
    g_swept = true;
}

}  // namespace coop::dev::pile_twin_drill
