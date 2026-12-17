// coop/dev/kreports_drill.cpp -- see coop/dev/kreports_drill.h.
//
// Every verdict is decided by an event: the guard's own count at the moment a copy's call is judged, or the host's word, sent
// behind the lanes' messages on the one ordered stream, that its Omega's chain began. A bound only says INVALID.

#include "coop/dev/kreports_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/kerfur_reports_guard.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/spawn_npc.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::kreports_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace K  = ue_wrap::kerfur;
namespace KG = coop::kerfur_reports_guard;

constexpr const char* kTag = "kreports";
constexpr DM::Tag kMark = DM::Tag::kKreports;
constexpr uint32_t kEnded = 1;      // either peer: it said its verdict, the other stops
constexpr uint32_t kChain = 2;      // host to client: its Omega's get-reports chain began
constexpr uint32_t kGuarded = 3;    // client to host: its copy's own get-reports calls were refused, none ran
constexpr uint32_t kCopyRan = 4;    // client to host: its copy ran a get-reports task of its own
constexpr const wchar_t* kOmegaClass = L"kerfurOmega_C";
constexpr const wchar_t* kDisc = L"prop_floppyDisc_R_C";
constexpr float kDiscAsideCm = 60.f;
constexpr uint32_t kChainTasks = 1;   // the chain's first doTask: the Omega has the disc and walks to its first dish
constexpr uint64_t kBoundMs = 120000;

enum class Step { WaitJoin, WaitOmega, Watch, Done };

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_chainSaid = false;
Step g_step = Step::WaitJoin;
uint64_t g_stepAt = 0;
uint32_t g_markBase = 0;
void* g_omega = nullptr;
KG::Counters g_base;

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::kreports_drill);
    return on;
}

uint64_t Now() { return ::GetTickCount64(); }

void Go(Step s) {
    g_step = s;
    g_stepAt = Now();
}

void Fact(const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[KREPORTS] [%c] %s", g_session && g_session->role() == coop::net::Role::Host ? 'H' : 'C', buf);
}

void End(RV::Outcome o, const char* why) {
    RV::Say(kTag, o, "%s", why);
    if (g_session) DM::Send(*g_session, kMark, kEnded);
    g_ended = true;
}

bool PeerSaid(uint32_t word) {
    const uint32_t n = DM::Count(kMark) - g_markBase;
    for (uint32_t k = 0; k < n; ++k)
        if (DM::TokenAt(kMark, g_markBase + k) == word) return true;
    return false;
}

bool Late(const char* why) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    End(RV::Outcome::Invalid, why);
    return true;
}

// The host's own Omega: the nearest to its body within 10 m.
void* FindOwnOmega() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return nullptr;
    struct Ctx { ue_wrap::FVector at; float best; void* found; } ctx{at, 1000.f * 1000.f, nullptr};
    void* const cls = ue_wrap::object_index::ClassByName(kOmegaClass);
    if (cls)
        ue_wrap::object_index::ForEachInstanceOfKind(cls, [](void* p, void* o, int32_t) {
            Ctx& c = *static_cast<Ctx*>(p);
            ue_wrap::FVector q{};
            if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || !E::TryGetActorLocation(o, q)) return;
            const float d = (q.X - c.at.X) * (q.X - c.at.X) + (q.Y - c.at.Y) * (q.Y - c.at.Y);
            if (d < c.best) {
                c.best = d;
                c.found = o;
            }
        }, &ctx);
    return ctx.found;
}

// HOST: a red disc into its own hand, then its own get_reports on its Omega, as its radial press runs it.
void HostStart(void* omega) {
    void* const me = coop::players::Registry::Get().Local();
    void* const cls = R::FindClass(kDisc);
    ue_wrap::FVector at{};
    if (!me || !cls || !E::TryGetActorLocation(me, at)) return End(RV::Outcome::Invalid, "the host or the disc did not read");
    void* const disc = E::SpawnActor(cls, ue_wrap::FVector{at.X + kDiscAsideCm, at.Y, at.Z});
    bool collected = false;
    if (!disc || !E::CallMainPlayerHoldObject(me, disc, collected) || !collected)
        return End(RV::Outcome::Invalid, "the host's pickup of a red disc did not take");
    g_base = KG::GetCounters();
    if (!K::RunActionName(omega, me, L"get_reports")) return End(RV::Outcome::Invalid, "the host's get_reports did not run");
    bool has = false;
    K::ReadHasFloppy(omega, has);
    Fact("the host's get_reports ran on its Omega (hasFloppy %d)", has ? 1 : 0);
    Go(Step::Watch);
}

void HostTick() {
    switch (g_step) {
    case Step::WaitJoin:
        for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers); ++i)
            if (g_session->IsSlotWorldReady(i) && coop::prop_snapshot::IsBracketClosed(i)) {
                coop::dev::spawn_npc::SpawnKerfurOmega();
                Fact("slot %d's join is over; an Omega spawned in front of the host", i);
                return Go(Step::WaitOmega);
            }
        return;
    case Step::WaitOmega:
        if ((g_omega = FindOwnOmega())) return HostStart(g_omega);
        Late("the host's Omega never stood");
        return;
    case Step::Watch: {
        const KG::Counters& c = KG::GetCounters();
        if (!g_chainSaid && c.hostTasks >= g_base.hostTasks + kChainTasks) {
            g_chainSaid = true;
            DM::Send(*g_session, kMark, kChain);
            Fact("the host's Omega's get-reports chain began (%u tasks; %u second chains refused)",
                 c.hostTasks - g_base.hostTasks, c.restartsRefused - g_base.restartsRefused);
        }
        if (PeerSaid(kCopyRan)) return End(RV::Outcome::Fail, "the client's Omega copy ran a get-reports task of its own");
        if (PeerSaid(kGuarded))
            return End(RV::Outcome::Pass, "the host's Omega runs its get-reports chain; the client's copy's own calls are "
                                          "refused and none ran");
        if (PeerSaid(kEnded)) {
            g_ended = true;
            return;
        }
        Late(g_chainSaid ? "the client's copy made no get-reports call to judge" : "the host's Omega never began its chain");
        return;
    }
    default:
        return;
    }
}

void ClientTick() {
    if (coop::players::Registry::Get().LocalPeerId() != 1) return;
    if (PeerSaid(kEnded)) {
        g_ended = true;
        return;
    }
    const KG::Counters& c = KG::GetCounters();
    if (c.copyTasksRun > g_base.copyTasksRun) {
        DM::Send(*g_session, kMark, kCopyRan);
        return End(RV::Outcome::Fail, "this client's Omega copy ran a get-reports task of its own");
    }
    // The copy's own call comes from its idle walk's failures, after the host's state reached it: the first one refused
    // once the host's chain runs is the verdict's event.
    const uint32_t refused = c.copyRefused - g_base.copyRefused;
    if (!PeerSaid(kChain) || refused == 0) return;
    Fact("the host's Omega's chain runs; this copy's get-reports calls refused %u, run %u", refused,
         c.copyTasksRun - g_base.copyTasksRun);
    DM::Send(*g_session, kMark, kGuarded);
    g_step = Step::Done;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(kMark);
        g_base = KG::GetCounters();
        Go(Step::WaitJoin);
    }
    if (g_ended || g_step == Step::Done || !session->connected()) return;
    if (session->role() == coop::net::Role::Host) HostTick();
    else ClientTick();
}

void OnDisconnect() {
    if (!On()) return;
    g_ended = g_chainSaid = false;
    g_omega = nullptr;
    g_markBase = DM::Count(kMark);
    g_base = KG::GetCounters();
    Go(Step::WaitJoin);
}

}  // namespace coop::dev::kreports_drill
