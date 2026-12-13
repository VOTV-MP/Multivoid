// coop/dev/lake_glow_drill.cpp -- see coop/dev/lake_glow_drill.h.
//
// Every step waits on an event: a marker the other peer sent behind the lane's own message (one ordered stream), or the
// spawn authority's own count at its refusal. A bound only says INVALID; a FAIL is said where it is known.

#include "coop/dev/lake_glow_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/lake_glow.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::lake_glow_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace LG = ue_wrap::lake_glow;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "lakeglow";
enum class Arm : uint8_t { Off, Glow, Join, Roll };

// The words (tag kLakeGlow). Host to slot 1: kOn (the host's glow turned on; the lane's state is ahead on the stream),
// kReady (the roll arm: go on). Slot 1 to the host: kSeen | active (what its copy holds), kRolled (its roll ran and its
// refusal count follows in the word's data). Either: kEnded.
constexpr uint32_t kEnded = 1, kOn = 2, kReady = 3, kSeenOff = 4, kSeenOn = 5, kRolledNone = 6, kRolledRefused = 7;
constexpr uint64_t kBoundMs = 90000;

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_host = false;
uint32_t g_markBase = 0;
int g_step = 0;
uint64_t g_stepAt = 0;

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::lake_glow_drill);
        return v == "glow" ? Arm::Glow : v == "join" ? Arm::Join : v == "roll" ? Arm::Roll : Arm::Off;
    }();
    return arm;
}

uint64_t Now() { return ::GetTickCount64(); }
void Go(int step) {
    g_step = step;
    g_stepAt = Now();
}

void Fact(const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[LAKEGLOW-DRILL] [%c] %s", g_host ? 'H' : 'C', buf);
}

void Say(uint32_t word) {
    if (g_host) DM::SendToSlot(*g_session, 1, DM::Tag::kLakeGlow, word);
    else DM::Send(*g_session, DM::Tag::kLakeGlow, word);
}

void End(RV::Outcome o, const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s", buf);
    if (g_session) Say(kEnded);
    g_ended = true;
}

bool Late(const char* what) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    End(RV::Outcome::Invalid, "%s did not come within %llu s", what, static_cast<unsigned long long>(kBoundMs / 1000));
    return true;
}

uint32_t PeerWord(uint32_t lo, uint32_t hi) {
    const uint32_t n = DM::Count(DM::Tag::kLakeGlow) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t w = DM::TokenAt(DM::Tag::kLakeGlow, g_markBase + k);
        if (w >= lo && w <= hi) return w;
    }
    return 0;
}

void* Glow() {
    void* found[1] = {};
    return LG::EnsureResolved() && ue_wrap::world_instances::Find(L"lakeglow_C", found, 1) > 0 ? found[0] : nullptr;
}

// ---- HOST ----
void HostTick(coop::net::Session& s) {
    switch (g_step) {
    case 0:  // the join arm's glow turns on before slot 1 is in the world, so only the join's snapshot can tell it
        if (CurrentArm() == Arm::Join) {
            void* const glow = Glow();
            if (!glow) return;
            if (s.IsSlotWorldReady(1)) return End(RV::Outcome::Invalid, "slot 1 was in the world before the glow turned on");
            Fact("the glow on before the join (ran=%d)", LG::ApplyActive(glow, true) ? 1 : 0);
        }
        return Go(1);
    case 1: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1))
            return;
        void* const glow = Glow();
        if (!glow) return End(RV::Outcome::Invalid, "no lake glow stands in the host's world");
        if (CurrentArm() == Arm::Roll) {
            Say(kReady);
            return Go(3);
        }
        if (CurrentArm() == Arm::Glow) Fact("the glow on (ran=%d)", LG::ApplyActive(glow, true) ? 1 : 0);
        bool on = false;
        if (!LG::TryReadActive(glow, on) || !on) return End(RV::Outcome::Invalid, "the host's glow did not turn on");
        Say(kOn);
        return Go(2);
    }
    case 2: {
        const uint32_t w = PeerWord(kSeenOff, kSeenOn);
        if (!w) return void(Late("slot 1's read of its glow"));
        if (w != kSeenOn) return End(RV::Outcome::Fail, "the host's glow is on and slot 1's copy is off");
        return End(RV::Outcome::Pass, "the host's glow is on and slot 1's copy is on (%s)",
                   CurrentArm() == Arm::Join ? "told at its join" : "told as it turned on");
    }
    case 3: {
        const uint32_t w = PeerWord(kRolledNone, kRolledRefused);
        if (!w) return void(Late("slot 1's roll"));
        if (w != kRolledRefused) return End(RV::Outcome::Fail, "slot 1's gamemode rolled the lake glow on its own");
        return End(RV::Outcome::Pass, "slot 1's own roll of the lake glow was refused");
    }
    default:
        return;
    }
}

// ---- CLIENT (slot 1) ----
void ClientTick(coop::net::Session&) {
    switch (g_step) {
    case 0:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        return Go(1);
    case 1: {
        if (CurrentArm() == Arm::Roll) {
            if (!PeerWord(kReady, kReady)) return void(Late("the host's ready word"));
            const uint64_t before = coop::spawn_authority::RefusalCount("gamemode.ticker_lakemonsert");
            void* const gm = ue_wrap::world_singleton::Gamemode();
            ue_wrap::ParamFrame f(gm ? R::FindDispatchFunctionCached(R::ClassOf(gm), L"ticker_lakemonsert") : nullptr);
            const bool ran = f.valid() && ue_wrap::Call(gm, f);
            const uint64_t after = coop::spawn_authority::RefusalCount("gamemode.ticker_lakemonsert");
            Fact("its own roll called (ran=%d), refusals %llu -> %llu", ran ? 1 : 0, static_cast<unsigned long long>(before),
                 static_cast<unsigned long long>(after));
            Say(after > before ? kRolledRefused : kRolledNone);
            return Go(9);
        }
        if (!PeerWord(kOn, kOn)) return void(Late("the host's glow"));
        void* const glow = Glow();
        bool on = false;
        if (!glow || !LG::TryReadActive(glow, on)) return End(RV::Outcome::Invalid, "the glow does not read here");
        Fact("its copy of the glow reads %s", on ? "on" : "off");
        Say(on ? kSeenOn : kSeenOff);
        return Go(9);
    }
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
        g_markBase = DM::Count(DM::Tag::kLakeGlow);
        Go(0);
    }
    if (g_ended) return;
    if (PeerWord(kEnded, kEnded)) {
        Fact("the other peer said its verdict -- this one stops");
        g_ended = true;
        return;
    }
    if (g_host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick(*session);
}

}  // namespace coop::dev::lake_glow_drill
