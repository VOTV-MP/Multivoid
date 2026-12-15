// coop/dev/sleep_events_drill.cpp -- see coop/dev/sleep_events_drill.h.
//
// Every step waits on an event: a marker the other peer sent behind the lane's own messages (one ordered stream), the
// sleep lane's state change, the lane's own count at its judge, the client's walk to its bed ending (the bot director), or
// (bed and treehouse) the client's body arriving in
// the host's pose stream, which no event announces. A bound only says INVALID; a FAIL is said where it is known.

#include "coop/dev/sleep_events_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/sleep_sync.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/sleep_events.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/sleep_event_actors.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::sleep_events_drill {
namespace {

namespace DM  = coop::dev::drill_marker;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace RV  = coop::rig_verdict;
namespace SE  = coop::sleep_events;
namespace SEA = ue_wrap::sleep_event_actors;
namespace SLP = ue_wrap::sleep;
namespace V   = ue_wrap::vitals;

constexpr const char* kTag = "sleepev";
constexpr const wchar_t* kDream = L"dream_dreambase_C";

enum class Arm : uint8_t { Off, Bed, Treehouse, Dream, Join, Forged };

// The words (tag kSleepEvents). Host to slot 1: kReady (the fixture stands, and in the dreamer arms the lane has told
// the client), kSawRest (the host holds slot 1 resting). Slot 1 to the host: kSlept, kWoke, kDreamt, kForged. Either:
// kEnded (its verdict is said, the other stops).
constexpr uint32_t kEnded = 1, kReady = 2, kSawRest = 3, kSlept = 4, kWoke = 5, kDreamt = 6, kForged = 7;

constexpr float kNeed = 30.f;          // the need the client sleeps from: its rest outlasts the nightmare roll's 25 s
constexpr float kBesideCm = 1000.f;    // the bed event stands this far from the client's body
constexpr float kLandedCm = 300.f;     // the client's body within this of the event's place is the wake's teleport
constexpr uint64_t kBoundMs = 90000;   // every wait that ends on no event says INVALID after this
constexpr float kBedReachCm = 150.f;   // the walk to the bed ends this near it
constexpr int kWalkDeadlineS = 120;

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_host = false;
uint32_t g_markBase = 0;
int g_step = 0;
uint64_t g_stepAt = 0;
SE::DevCounts g_base{};
ue_wrap::FVector g_target{};
std::shared_ptr<coop::director::BackgroundWalk> g_walk;   // CLIENT: the walk to the bed it sleeps in
void* g_bed = nullptr;
bool g_sawRest = false, g_sawWake = false;  // HOST: slot 1's edges, from the sleep lane

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::sleep_events_drill);
        return v == "bed" ? Arm::Bed : v == "treehouse" ? Arm::Treehouse : v == "dream" ? Arm::Dream
             : v == "join" ? Arm::Join : v == "forged" ? Arm::Forged : Arm::Off;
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
    UE_LOGI("[SLEEPEV-DRILL] [%c] %s", g_host ? 'H' : 'C', buf);
}

void End(RV::Outcome o, const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s", buf);
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    if (g_session) {
        if (g_host) DM::SendToSlot(*g_session, 1, DM::Tag::kSleepEvents, kEnded);
        else DM::Send(*g_session, DM::Tag::kSleepEvents, kEnded);
    }
    g_ended = true;
}

bool Late(const char* what) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    End(RV::Outcome::Invalid, "%s did not come within %llu s", what, static_cast<unsigned long long>(kBoundMs / 1000));
    return true;
}

bool PeerSaid(uint32_t word) {
    const uint32_t n = DM::Count(DM::Tag::kSleepEvents) - g_markBase;
    for (uint32_t k = 0; k < n; ++k)
        if (DM::TokenAt(DM::Tag::kSleepEvents, g_markBase + k) == word) return true;
    return false;
}

void Say(uint32_t word) {
    if (g_host) DM::SendToSlot(*g_session, 1, DM::Tag::kSleepEvents, word);
    else DM::Send(*g_session, DM::Tag::kSleepEvents, word);
}

void* Spawn(const wchar_t* cls, const ue_wrap::FVector& at) {
    void* const c = R::FindClass(cls);
    return c ? E::SpawnActor(c, at) : nullptr;
}

int CountOf(const wchar_t* cls) {
    void* found[4];
    return ue_wrap::world_instances::Find(cls, found, 4);
}

bool GmCall(const wchar_t* fn) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    ue_wrap::ParamFrame f(gm ? R::FindDispatchFunctionCached(R::ClassOf(gm), fn) : nullptr);
    return f.valid() && ue_wrap::Call(gm, f);
}

bool WakeArm() { return CurrentArm() == Arm::Bed || CurrentArm() == Arm::Treehouse; }
bool DreamArm() { return CurrentArm() == Arm::Dream || CurrentArm() == Arm::Join; }

// ---- HOST ----
void OnPeerRest(int slot, coop::net::SleepPeerState state) {
    if (!g_host || slot != 1 || g_ended) return;
    if (state == coop::net::SleepPeerState::Resting) g_sawRest = true;
    if (state == coop::net::SleepPeerState::Awake && g_sawRest) g_sawWake = true;
}

bool MayStartHost(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

void* PuppetBody() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// The fixture: a wake event beside slot 1, or a dreamer by the host.
void StandFixture() {
    ue_wrap::FVector at{};
    if (WakeArm()) {
        void* const body = PuppetBody();
        if (!body || !E::TryGetActorLocation(body, at)) return End(RV::Outcome::Invalid, "slot 1's body does not read here");
        if (CurrentArm() == Arm::Bed) {
            const ue_wrap::FVector ev{at.X + kBesideCm, at.Y, at.Z};
            if (!Spawn(L"bedEvent_C", ev)) return End(RV::Outcome::Invalid, "a bedEvent_C did not spawn");
            g_target = ue_wrap::FVector{ev.X, ev.Y - 100.f, ev.Z + 80.f};
        } else {
            if (!SEA::TreehousePillowAt(g_target)) return End(RV::Outcome::Invalid, "no treehouse pillow stands in this world");
            if (!Spawn(L"event_arirTreehouseSleep_C", at)) return End(RV::Outcome::Invalid, "the treehouse sleep did not spawn");
        }
        Fact("the wake event stands; slot 1 must land at %.0f %.0f %.0f", g_target.X, g_target.Y, g_target.Z);
        return;
    }
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !E::TryGetActorLocation(me, at)) return End(RV::Outcome::Invalid, "the host's body does not read");
    if (!Spawn(L"dreamer_dreambase_C", at)) return End(RV::Outcome::Invalid, "a dreamer_dreambase_C did not spawn");
    SEA::Dreamer d;
    const bool read = SEA::FirstDreamer(d);
    Fact("a dreamer stands (read %d, dream %s)", read ? 1 : 0, std::string(d.dream.begin(), d.dream.end()).c_str());
}

void HostTick(coop::net::Session& s) {
    const SE::DevCounts c = SE::DevRead();
    switch (g_step) {
    case 0:  // the join arm's dreamer stands before slot 1 is in the world, so only the join cut can tell it
        if (CurrentArm() == Arm::Join) {
            if (s.IsSlotWorldReady(1)) return End(RV::Outcome::Invalid, "slot 1 was in the world before the dreamer stood");
            StandFixture();
        }
        return Go(1);
    case 1:
        if (!MayStartHost(s) || !PuppetBody()) return;
        g_base = c;
        if (CurrentArm() != Arm::Join) StandFixture();
        if (g_ended) return;
        return Go(2);
    case 2:  // the dreamer arms: the word follows the lane's own state on the ordered stream
        if ((CurrentArm() == Arm::Dream || CurrentArm() == Arm::Forged) && c.dreamerEdges == g_base.dreamerEdges)
            return void(Late("the lane's read of the dreamer's BeginPlay"));
        Say(kReady);
        Fact("slot 1 told to go on");
        return Go(3);
    case 3:
        if (CurrentArm() == Arm::Forged) {
            if (!PeerSaid(kForged)) return void(Late("slot 1's forged claim"));
            return Go(6);
        }
        if (!g_sawRest) return void(Late("slot 1's rest"));
        Say(kSawRest);
        Fact("the host holds slot 1 resting");
        return Go(DreamArm() ? 5 : 4);
    case 4: {  // the wake arms
        if (!g_sawWake || c.wakesJudged == g_base.wakesJudged) return void(Late("the lane's take of slot 1's wake"));
        if (c.wakeEventsRun == g_base.wakeEventsRun) {
            return End(RV::Outcome::Fail, "slot 1 woke and the host ran no wake event for it (the event stands: %d)",
                       CountOf(CurrentArm() == Arm::Bed ? L"bedEvent_C" : L"event_arirTreehouseSleep_C"));
        }
        ue_wrap::FVector at{};
        void* const body = PuppetBody();
        if (body && E::TryGetActorLocation(body, at)) {
            const float d = std::sqrt((at.X - g_target.X) * (at.X - g_target.X) + (at.Y - g_target.Y) * (at.Y - g_target.Y) +
                                      (at.Z - g_target.Z) * (at.Z - g_target.Z));
            if (d <= kLandedCm)
                return End(RV::Outcome::Pass, "slot 1 woke, the host ran the %s event for it, and its body stands %.0f cm "
                           "from the event's place", CurrentArm() == Arm::Bed ? "bed" : "treehouse", d);
        }
        return void(Late("slot 1's body at the event's place"));
    }
    case 5:  // the dreamer arms: the client's word follows its claim
        if (!PeerSaid(kDreamt)) return void(Late("slot 1's dream"));
        return Go(6);
    case 6: {
        // The claim goes ahead of the client's word on the ordered stream: with the word here and no claim, none was sent.
        if (c.claimsReceived == g_base.claimsReceived)
            return End(RV::Outcome::Fail, "slot 1's word came, and no claim of the host's dreamer came before it");
        if (c.claimsTaken + c.claimsRefused == g_base.claimsTaken + g_base.claimsRefused)
            return void(Late("the host's judge of the claim"));
        SEA::Dreamer d;
        const bool stands = SEA::FirstDreamer(d);
        if (CurrentArm() == Arm::Forged) {
            if (c.claimsTaken != g_base.claimsTaken || !stands)
                return End(RV::Outcome::Fail, "the host took an awake client's claim: its dreamer ended");
            return End(RV::Outcome::Pass, "the host refused an awake client's claim and its dreamer still waits");
        }
        if (c.claimsTaken == g_base.claimsTaken) return End(RV::Outcome::Fail, "the host refused slot 1's claim of its dream");
        if (stands) return End(RV::Outcome::Fail, "the host took slot 1's claim, and a dreamer still waits");
        return End(RV::Outcome::Pass, "slot 1 dreamt the host's dreamer (%s), and the host's dreamer ended",
                   CurrentArm() == Arm::Join ? "told at its join cut" : "told as it stood");
    }
    default:
        return;
    }
}

// ---- CLIENT (slot 1) ----
bool MayStartClient() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void SetBedDreamChance(void* bed, float p) {
    const int32_t off = bed ? R::FindPropertyOffset(R::ClassOf(bed), L"dreamProb") : -1;
    if (off >= 0) *reinterpret_cast<float*>(static_cast<char*>(bed) + off) = p;
    // The player's own setting gates every roll at 0: a rig copy with nightmares turned off never dreams.
    void* const gm = ue_wrap::world_singleton::Gamemode();
    int32_t on = -1;
    uint8_t mask = 0;
    if (gm && R::FindBoolProperty(R::ClassOf(gm), L"nightmaresEnabled", on, mask) && on >= 0)
        static_cast<uint8_t*>(gm)[on] |= mask;
}

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    // The dream arms hold the need from the sleep to the dream: a rest runs it at the game's 20, and would end before the
    // roll 25 s in.
    if (DreamArm() && (g_step == 2 || g_step == 3)) V::Write(V::Field::Sleep, kNeed);
    switch (g_step) {
    case 0:
        if (!MayStartClient()) return;
        Fact("in the host's world");
        return Go(1);
    case 1:
        if (!PeerSaid(kReady)) return void(Late("the host's ready word"));
        if (CurrentArm() == Arm::Forged) {
            if (!SE::DevRead().waitingHere) return End(RV::Outcome::Invalid, "the host's dreamer was not told here");
            // A claim the game never asked for: this client is awake, with no nightmare.
            coop::net::DreamerPayload p{};
            p.waiting = 1;
            const char* const name = "dream_dreambase_C";
            p.dream.len = static_cast<uint8_t>(std::strlen(name));
            std::memcpy(p.dream.data, name, p.dream.len);
            s.SendReliable(coop::net::ReliableKind::DreamerClaim, &p, sizeof(p));
            Say(kForged);
            Fact("a claim sent while awake");
            return Go(9);
        }
        {
            // The bed nearest this player, walked to with the director before it sleeps there.
            ue_wrap::FVector at{}, b{};
            E::TryGetActorLocation(me, at);
            g_bed = SLP::NearestBed(at);
            if (!g_bed || !E::TryGetActorLocation(g_bed, b)) return End(RV::Outcome::Invalid, "no bed stands near slot 1");
            g_walk = coop::director::StartBackgroundWalk(b, kBedReachCm, kWalkDeadlineS);
            if (!g_walk) return End(RV::Outcome::Invalid, "the walk to the bed did not start");
            Fact("walks to %ls", R::ClassNameOf(g_bed).c_str());
        }
        return Go(7);
    case 7: {  // the walk's end, then the sleep
        if (!g_walk || g_walk->state.load() == 0) return void(Late("the walk to the bed"));
        if (g_walk->state.load() == 2) return End(RV::Outcome::Invalid, "the walk to the bed did not arrive");
        if (DreamArm()) SetBedDreamChance(g_bed, 1.f);  // the roll wins: this rest's nightmare is certain
        V::Write(V::Field::Sleep, kNeed);                // a bed refuses a rested player
        const bool slept = SLP::CallSleep(g_bed);
        Fact("sleeps in %ls (ran=%d, held dreamer %d)", R::ClassNameOf(g_bed).c_str(), slept ? 1 : 0,
             SE::DevRead().waitingHere ? 1 : 0);
        if (!slept) return End(RV::Outcome::Invalid, "the bed's sleep did not run");
        Say(kSlept);
        return Go(2);
    }
    case 2:
        if (!PeerSaid(kSawRest)) return void(Late("the host's word that it holds this rest"));
        if (DreamArm()) return Go(3);
        Fact("wakes (ran=%d)", GmCall(L"wakeup") ? 1 : 0);
        Say(kWoke);
        return Go(9);
    case 3:  // the nightmare roll, 25 s into the rest, wins at the bed's certain chance
        if (!SLP::IsDreaming()) {
            if (!SLP::IsSleeping() && !coop::sleep_sync::LocalInBed()) return End(RV::Outcome::Invalid, "the rest ended before its roll");
            return void(Late("this rest's nightmare"));
        }
        if (CountOf(kDream) == 0)
            return End(RV::Outcome::Fail, "this nightmare is not the host's waiting dream (claimed %u, held %d)",
                       SE::DevRead().dreamsClaimed, SE::DevRead().waitingHere ? 1 : 0);
        Fact("dreams the host's waiting dream");
        Say(kDreamt);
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
        g_markBase = DM::Count(DM::Tag::kSleepEvents);
        coop::sleep_sync::SubscribePeerRest(&OnPeerRest);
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
    if (CurrentArm() == Arm::Off || !g_started || g_ended) return;
    if (!g_host) return;
    Fact("slot 1 left before the verdict");
}

}  // namespace coop::dev::sleep_events_drill
