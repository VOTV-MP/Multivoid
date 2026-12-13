// coop/dev/bed_fire_drill.cpp -- see coop/dev/bed_fire_drill.h.
//
// Every step waits on an event: a marker the other peer sent behind the lane's own messages (one ordered stream), the
// lane's own count at its judge, the walk's end, or a fire's birth here. A bound only says INVALID; a FAIL is said where
// it is known.

#include "coop/dev/bed_fire_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/sleep_sync.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bed_fire.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <memory>
#include <string>

namespace coop::dev::bed_fire_drill {
namespace {

namespace BF = coop::bed_fire;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace V  = ue_wrap::vitals;

constexpr const char* kTag = "bedfire";
enum class Arm : uint8_t { Off, Ask, Forged };

// The words (tag kBedFire). Host to slot 1: kReady. Slot 1 to the host: kLit (its cigarette made a fire, and its ask, if
// any, is ahead on the stream), kForged (the forged ask is ahead), kMirror (it holds the host's fire's copy). Either:
// kEnded.
constexpr uint32_t kEnded = 1, kReady = 2, kLit = 3, kForged = 4, kMirror = 5;

constexpr float kBedReachCm = 150.f;   // the walk ends this near the bed
constexpr int kWalkDeadlineS = 120;
constexpr float kNeed = 30.f;          // the sleep need slot 1 lies down with: a bed refuses a rested player
constexpr int kMaxTicks = 400;         // the cigarette's first tick wins its 4% roll well inside this
constexpr uint64_t kBoundMs = 90000;   // every wait that ends on no event says INVALID after this

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_host = false;
uint32_t g_markBase = 0;
int g_step = 0;
uint64_t g_stepAt = 0;
BF::DevCounts g_base{};
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
void* g_bed = nullptr;
void* g_cig = nullptr;
int g_ticks = 0;

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::bed_fire_drill);
        return v == "ask" ? Arm::Ask : v == "forged" ? Arm::Forged : Arm::Off;
    }();
    return arm;
}

uint64_t Now() { return ::GetTickCount64(); }
void Go(int step) {
    g_step = step;
    g_stepAt = Now();
}

void Fact(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[BEDFIRE-DRILL] [%c] %s", g_host ? 'H' : 'C', buf);
}

void Say(uint32_t word) {
    if (g_host) DM::SendToSlot(*g_session, 1, DM::Tag::kBedFire, word);
    else DM::Send(*g_session, DM::Tag::kBedFire, word);
}

void End(RV::Outcome o, const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s", buf);
    if (g_session) Say(kEnded);
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_ended = true;
}

bool Late(const char* what) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    End(RV::Outcome::Invalid, "%s did not come within %llu s", what, static_cast<unsigned long long>(kBoundMs / 1000));
    return true;
}

bool PeerSaid(uint32_t word) {
    const uint32_t n = DM::Count(DM::Tag::kBedFire) - g_markBase;
    for (uint32_t k = 0; k < n; ++k)
        if (DM::TokenAt(DM::Tag::kBedFire, g_markBase + k) == word) return true;
    return false;
}

int Fires(bool mirroredOnly) {
    void* found[16];
    const int n = ue_wrap::world_instances::Find(L"fire_C", found, 16);
    int c = 0;
    for (int i = 0; i < n; ++i) c += !mirroredOnly || coop::world_actor_sync::IsMirroredActor(found[i]);
    return c;
}

// ---- HOST ----
void HostTick(coop::net::Session& s) {
    const BF::DevCounts c = BF::DevRead();
    switch (g_step) {
    case 0:
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1))
            return;
        g_base = c;
        Say(kReady);
        Fact("slot 1 told to go on");
        return Go(1);
    case 1: {
        const uint32_t word = CurrentArm() == Arm::Ask ? kLit : kForged;
        if (!PeerSaid(word)) return void(Late("slot 1's fire"));
        // The ask goes ahead of the word on the ordered stream: with the word here and no ask, none was sent.
        if (c.received == g_base.received)
            return End(RV::Outcome::Fail, "slot 1's cigarette made a fire, and no ask of it reached the host");
        return Go(2);
    }
    case 2:
        if (c.started + c.refused == g_base.started + g_base.refused) return void(Late("the host's judge of the ask"));
        if (CurrentArm() == Arm::Forged) {
            if (c.started != g_base.started) return End(RV::Outcome::Fail, "the host started a fire an awake client asked");
            return End(RV::Outcome::Pass, "the host refused a fire an awake client asked");
        }
        if (c.started == g_base.started) return End(RV::Outcome::Fail, "the host refused slot 1's fire in its bed");
        Fact("the host started slot 1's fire (fires here %d)", Fires(false));
        return Go(3);
    case 3:
        if (!PeerSaid(kMirror)) return void(Late("slot 1's copy of the host's fire"));
        return End(RV::Outcome::Pass, "slot 1's cigarette fire was asked of the host, the host started it, and slot 1 holds its "
                   "copy and none of its own");
    default:
        return;
    }
}

// ---- CLIENT (slot 1) ----
void* GmObject(const wchar_t* field, int32_t* offOut) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    const int32_t off = gm ? R::FindPropertyOffset(R::ClassOf(gm), field) : -1;
    if (offOut) *offOut = off;
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(gm) + off) : nullptr;
}

// One run of the cigarette's tick as its first, its player asleep in the bed: cig_C's own roll, wake and fire.
void CigTick() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    int32_t offBed = -1;
    if (!GmObject(L"bed", &offBed) && gm && offBed >= 0) *reinterpret_cast<void**>(static_cast<char*>(gm) + offBed) = g_bed;
    const int32_t offFirst = R::FindPropertyOffset(R::ClassOf(g_cig), L"firstTick");
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(g_cig), L"ReceiveTick"));
    if (offFirst < 0 || !f.valid()) return End(RV::Outcome::Invalid, "the cigarette's tick does not resolve");
    *reinterpret_cast<bool*>(static_cast<char*>(g_cig) + offFirst) = true;  // the first tick's branch runs while it is set
    f.Set<float>(L"DeltaSeconds", 0.01f);
    ue_wrap::Call(g_cig, f);
    V::Write(V::Field::MaxHealth, 100.f);  // the tick's own damage and its max-health cut, put back
    V::Write(V::Field::Health, 100.f);
    ++g_ticks;
}

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    switch (g_step) {
    case 0:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        return Go(1);
    case 1: {
        if (!PeerSaid(kReady)) return void(Late("the host's ready word"));
        ue_wrap::FVector at{};
        E::TryGetActorLocation(me, at);
        if (CurrentArm() == Arm::Forged) {
            // An ask the game never made: this player is awake and smoked nothing.
            coop::net::FireAskPayload p{};
            s.SendReliable(coop::net::ReliableKind::FireAsk, &p, sizeof(p));
            Say(kForged);
            Fact("a fire asked while awake");
            return Go(9);
        }
        g_bed = ue_wrap::sleep::NearestBed(at);
        ue_wrap::FVector b{};
        if (!g_bed || !E::TryGetActorLocation(g_bed, b)) return End(RV::Outcome::Invalid, "no bed stands near slot 1");
        g_walk = coop::director::StartBackgroundWalk(b, kBedReachCm, kWalkDeadlineS);
        if (!g_walk) return End(RV::Outcome::Invalid, "the walk to the bed did not start");
        Fact("walks to %ls", R::ClassNameOf(g_bed).c_str());
        return Go(2);
    }
    case 2: {
        if (!g_walk || g_walk->state.load() == 0) return void(Late("the walk to the bed"));
        if (g_walk->state.load() == 2) return End(RV::Outcome::Invalid, "the walk to the bed did not arrive");
        ue_wrap::FVector b{};
        E::TryGetActorLocation(g_bed, b);
        void* const cls = R::FindClass(L"cig_C");
        g_cig = cls ? E::SpawnActor(cls, ue_wrap::FVector{b.X, b.Y, b.Z + 80.f}) : nullptr;
        if (!g_cig) return End(RV::Outcome::Invalid, "a cigarette did not spawn");
        int32_t offGm = R::FindPropertyOffset(R::ClassOf(g_cig), L"gamemode");
        void** const cigGm = offGm >= 0 ? reinterpret_cast<void**>(static_cast<char*>(g_cig) + offGm) : nullptr;
        if (cigGm && !*cigGm) *cigGm = ue_wrap::world_singleton::Gamemode();
        // It lies down in the bed, as the cigarette's roll needs its player asleep; the sleep lane tells the host the rest.
        V::Write(V::Field::Sleep, kNeed);
        if (!ue_wrap::sleep::CallSleep(g_bed)) return End(RV::Outcome::Invalid, "the bed's sleep did not run");
        g_base = BF::DevRead();
        Fact("in the bed; a cigarette lit (fires here %d)", Fires(false));
        return Go(5);
    }
    case 5:  // asleep, and the host told of the rest before the cigarette's first tick
        if (!ue_wrap::sleep::IsSleeping() || !coop::sleep_sync::LocalInBed()) return void(Late("this player's sleep"));
        return Go(3);
    case 3: {  // one tick a frame, until the roll makes a fire and the lane takes it: asked and ended, or (the red) kept
        const BF::DevCounts c = BF::DevRead();
        if (c.asked != g_base.asked || c.kept != g_base.kept) {
            Fact("the cigarette's fire after %d tick(s): refused at its birth %u, asked %u, kept %u", g_ticks,
                 c.refusedBirth - g_base.refusedBirth, c.asked - g_base.asked, c.kept - g_base.kept);
            Say(kLit);
            return Go(4);
        }
        if (g_ticks >= kMaxTicks) return End(RV::Outcome::Invalid, "the cigarette made no fire in %d ticks", g_ticks);
        return CigTick();
    }
    case 4:  // the host's fire, as its copy
        if (Fires(true) == 0) return void(Late("the host's fire here"));
        if (Fires(false) != Fires(true)) return End(RV::Outcome::Fail, "slot 1 holds a fire of its own beside the host's");
        Say(kMirror);
        Fact("holds the host's fire");
        return Go(9);
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        g_host = session->role() == coop::net::Role::Host;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kBedFire);
        Go(0);
    }
    if (g_ended) return;
    if (PeerSaid(kEnded)) {
        Fact("the other peer said its verdict -- this one stops");
        g_ended = true;
        return;
    }
    if (g_host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick(*session);
}

void OnDisconnect() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::bed_fire_drill
