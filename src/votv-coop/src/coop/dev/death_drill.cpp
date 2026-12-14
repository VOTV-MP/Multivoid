// coop/dev/death_drill.cpp -- see coop/dev/death_drill.h.

#include "coop/dev/death_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"         // IsWorldSettled
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::death_drill {
namespace {

namespace DC = coop::dev::drill_chat;
namespace DR = coop::death_revive;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace V  = ue_wrap::vitals;

constexpr const char* kVerdict = "death";
constexpr const char* kHead = "[DEATH-DRILL] ";
constexpr const char* kC = "[DEATH-DRILL] C ";   // client 1's marks in the lobby chat
constexpr const char* kH = "[DEATH-DRILL] H ";   // the host's
constexpr uint64_t kStepBoundMs = 300000;        // a step that waits on the other peer, a death or a revive

enum class Mode : uint8_t { Off, DeadBit };
Mode TheMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::death_drill);
        return v == "deadbit" ? Mode::DeadBit : Mode::Off;
    }();
    return m;
}

std::atomic<coop::net::Session*> g_session{nullptr};
int g_step = 0;
uint64_t g_stepAt = 0;
uint32_t g_cleanups = 0;     // death_revive's ended cleanups when slot 1 died
float g_healthAtKill = 0.f;

void Next(int step) {
    g_step = step;
    g_stepAt = coop::net::NowMs();
}
bool Expired() { return coop::net::NowMs() - g_stepAt > kStepBoundMs; }

void Ends(RV::Outcome o, const char* why) {
    if (o == RV::Outcome::Pass) UE_LOGI("%sPASS: %s", kHead, why);
    else UE_LOGW("%s%s: %s", kHead, o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    RV::Say(kVerdict, o, "%s", why);
    g_step = 99;
    // A client's end is told to the host, whose wait on the arm ends with it.
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (s && s->role() == coop::net::Role::Client) DC::Say(std::string(kC) + "end");
}

// The host's wait on an arm the client ended.
bool ClientEnded() { return DC::SeenHas(std::string(kC) + "end"); }

// The revive's own readiness, and the spawn protection over: a death before them is not the steady state's.
bool Armed(void* local) {
    if (!coop::net_pump::IsWorldSettled() || DR::ArmReadyAfterPawnMs() < 0) return false;
    bool invinc = true;
    return E::ReadMainPlayerStartInvinc(local, invinc) && !invinc;
}

bool Dead(void* local) {
    bool ragdoll = false, dead = false;
    return E::ReadMainPlayerRagdollState(local, ragdoll, dead) && dead;
}

// The revive that answered this death has run and its screen cleanup ended.
bool Revived() { return DR::ScreenCleanupsEnded() > g_cleanups && DR::LastReviveSucceeded(); }

// ---- deadbit ----

void ClientDeadBit(void* local) {
    if (g_step == 0) {
        if (!Armed(local)) return;
        g_cleanups = DR::ScreenCleanupsEnded();
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(local), L"kill"));
        if (!f.valid() || !ue_wrap::Call(local, f)) return Ends(RV::Outcome::Invalid, "the player's own kill did not run");
        float health = 0.f;
        V::Read(V::Field::Health, &health);
        if (!Dead(local)) return Ends(RV::Outcome::Invalid, "the kill left the player alive");
        if (health <= 0.f) return Ends(RV::Outcome::Invalid, "the kill took the health to 0, so the arm tests no bit");
        g_healthAtKill = health;
        char b[64];
        std::snprintf(b, sizeof(b), "%sk %.0f", kC, health);
        DC::Say(b);
        UE_LOGI("%sclient: killed by its own kill, health left %.0f", kHead, health);
        return Next(1);
    }
    if (g_step == 1 && Revived()) {
        DC::Say(std::string(kC) + "r");
        UE_LOGI("%sclient: revived", kHead);
        Next(2);
    }
}

void HostDeadBit() {
    std::string rest;
    if (g_step == 0) {
        if (!DC::SeenRestOf(std::string(kC) + "k ", &rest)) return;
        UE_LOGI("%shost: slot 1 says it died with health %s left -- reading its life", kHead, rest.c_str());
        return Next(1);
    }
    if (g_step != 1) return;
    if (coop::players::Registry::Get().LifeOf(1) == coop::players::PuppetLife::Dead)
        return Ends(RV::Outcome::Pass, "the host read slot 1 dead, its health left by its own kill");
    if (DC::SeenHas(std::string(kC) + "r"))
        return Ends(RV::Outcome::Fail, "slot 1 was revived and the host never read it dead");
    if (Expired()) Ends(RV::Outcome::Invalid, "slot 1 was not revived, and not read dead");
}

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    if (TheMode() == Mode::Off || g_step == 99) return;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (g_stepAt == 0) g_stepAt = coop::net::NowMs();
    if (s->role() == coop::net::Role::Host) {
        if (ClientEnded()) return Ends(RV::Outcome::Invalid, "slot 1 ended the arm (its log says why)");
        HostDeadBit();
        return;
    }
    auto& reg = coop::players::Registry::Get();
    void* const local = reg.Local();
    if (reg.LocalPeerId() != 1 || !local) return;
    ClientDeadBit(local);
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    g_step = 0;
    g_stepAt = 0;
    g_cleanups = 0;
    g_healthAtKill = 0.f;
}

}  // namespace coop::dev::death_drill
