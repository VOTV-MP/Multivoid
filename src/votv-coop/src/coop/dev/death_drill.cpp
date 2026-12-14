// coop/dev/death_drill.cpp -- see coop/dev/death_drill.h.

#include "coop/dev/death_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"   // StartBackgroundWalk: the walk after the revive
#include "coop/dev/drill_chat.h"
#include "coop/dev/set_clock.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/death_gameover.h"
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
#include "ue_wrap/engine/screen_state.h"
#include "ue_wrap/world/bad_sun.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

namespace coop::dev::death_drill {
namespace {

namespace DC = coop::dev::drill_chat;
namespace DR = coop::death_revive;
namespace E  = ue_wrap::engine;
namespace GO = coop::death_revive::gameover;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace V  = ue_wrap::vitals;

constexpr const char* kVerdict = "death";
constexpr const char* kHead = "[DEATH-DRILL] ";
constexpr const char* kC = "[DEATH-DRILL] C ";   // client 1's marks in the lobby chat
constexpr const char* kH = "[DEATH-DRILL] H ";   // the host's
constexpr uint64_t kStepBoundMs = 300000;        // a step that waits on the other peer, a death or a revive
constexpr float kSunHealth = 10.f;               // the sun's own damage (2-3 a hit in the open) ends this soon
constexpr float kWalkCm = 300.f;

enum class Mode : uint8_t { Off, DeadBit, GameOver };
Mode TheMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::death_drill);
        return v == "deadbit" ? Mode::DeadBit : v == "gameover" ? Mode::GameOver : Mode::Off;
    }();
    return m;
}

std::atomic<coop::net::Session*> g_session{nullptr};
int g_step = 0;
uint64_t g_stepAt = 0;
uint32_t g_cleanups = 0;     // death_revive's ended cleanups when slot 1 died
float g_healthAtKill = 0.f;
bool g_sawGameOver = false;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_birthsAt = 0;    // game-over sequences born before the sun came
bool g_diedSaid = false;
bool g_hostReadDead = false;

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

// ---- gameover ----

void ClientGameOver(void* local) {
    switch (g_step) {
    case 0:
        if (!Armed(local)) return;
        g_cleanups = DR::ScreenCleanupsEnded();
        DC::Say(std::string(kC) + "open");
        return Next(1);
    case 1: {
        void* sun = nullptr;
        if (ue_wrap::bad_sun::CountLive(&sun, 1) <= 0) {
            if (Expired()) Ends(RV::Outcome::Invalid, "no Bad Sun came to this copy");
            return;
        }
        g_birthsAt = GO::Births();
        UE_LOGI("%sclient: its Bad Sun lives; health to %.0f (ok=%d)", kHead, kSunHealth,
                V::Write(V::Field::Health, kSunHealth) ? 1 : 0);
        return Next(2);
    }
    case 2:
        // The sequence's birth, as the revive's own watch heard it from the object index.
        if (!g_sawGameOver && GO::Births() > g_birthsAt) {
            g_sawGameOver = true;
            UE_LOGI("%sclient: the game-over sequence runs", kHead);
        }
        if (!g_diedSaid && Dead(local)) {
            g_diedSaid = true;
            float health = -1.f;
            V::Read(V::Field::Health, &health);
            UE_LOGI("%sclient: the sun's death, health %.1f at the dead edge", kHead, health);
        }
        if (!Revived()) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the sun did not kill the player, or no revive answered");
            return;
        }
        if (!g_sawGameOver) return Ends(RV::Outcome::Invalid, "the death ran no game-over sequence");
        {
            ue_wrap::FVector at{};
            E::TryGetActorLocation(local, at);
            g_walk = coop::director::StartBackgroundWalk(ue_wrap::FVector{at.X + kWalkCm, at.Y, at.Z}, 100.f, 30);
            UE_LOGI("%sclient: revived; a %.0f cm walk from (%.0f,%.0f,%.0f)", kHead, kWalkCm, at.X, at.Y, at.Z);
        }
        return Next(3);
    case 3: {
        if (!g_walk || g_walk->state.load() == 0) return;
        const bool arrived = g_walk->state.load() == 1;
        const E::ScreenState s = E::ReadScreenState();
        const bool own = s.viewTarget.find(L"mainPlayer") != std::wstring::npos;
        const bool paused = E::IsGamePaused();
        char why[300];
        std::snprintf(why, sizeof(why),
                      "the walk %s; on the viewport game-over screens %d, black screens %d; sequences left %d; view '%ls'; paused %d",
                      arrived ? "arrived" : "did not arrive", s.gameOverOnScreen, s.blackOnScreen, s.gameOverLive,
                      s.viewTarget.c_str(), paused ? 1 : 0);
        const bool pass = s.listed && arrived && own && !paused && s.gameOverOnScreen == 0 && s.blackOnScreen == 0 &&
                          s.gameOverLive == 0;
        return Ends(pass ? RV::Outcome::Pass : RV::Outcome::Fail, why);
    }
    default: return;
    }
}

void HostGameOver() {
    // What the host's judges read of slot 1 while its revive waits on the sequence (logged, not judged).
    if (g_step == 1 && !g_hostReadDead && coop::players::Registry::Get().LifeOf(1) == coop::players::PuppetLife::Dead) {
        g_hostReadDead = true;
        UE_LOGI("%shost: reads slot 1 dead", kHead);
    }
    if (g_step != 0 || !DC::SeenHas(std::string(kC) + "open")) return;
    const bool clock = coop::dev::set_clock::ApplyTimeFraction((8.f * 60.f) / 1440.f);
    const bool spawned = ue_wrap::bad_sun::CallSpawn();
    UE_LOGI("%shost: the clock to 08:00 (ok=%d), the Bad Sun spawned (ok=%d)", kHead, clock ? 1 : 0, spawned ? 1 : 0);
    if (!clock || !spawned) return Ends(RV::Outcome::Invalid, "the host could not set the morning or spawn the Bad Sun");
    Next(1);
}

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    if (TheMode() == Mode::Off || g_step == 99) return;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (g_stepAt == 0) g_stepAt = coop::net::NowMs();
    if (s->role() == coop::net::Role::Host) {
        // The gameover arm is slot 1's to judge: its end ends the host's part, with no line of the host's.
        if (ClientEnded()) {
            if (TheMode() == Mode::GameOver) g_step = 99;
            else Ends(RV::Outcome::Invalid, "slot 1 ended the arm (its log says why)");
            return;
        }
        if (TheMode() == Mode::DeadBit) HostDeadBit();
        else HostGameOver();
        return;
    }
    auto& reg = coop::players::Registry::Get();
    void* const local = reg.Local();
    if (reg.LocalPeerId() != 1 || !local) return;
    if (TheMode() == Mode::DeadBit) ClientDeadBit(local);
    else ClientGameOver(local);
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    g_step = 0;
    g_stepAt = 0;
    g_cleanups = 0;
    g_healthAtKill = 0.f;
    g_sawGameOver = false;
    g_birthsAt = 0;
    g_diedSaid = false;
    g_hostReadDead = false;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::death_drill
