// coop/dev/gameover_drill.cpp -- see coop/dev/gameover_drill.h. Every step ends on a state this peer reads; a step's
// bound only says INVALID, and after a verdict no step runs. The achievement watch stays.

#include "coop/dev/gameover_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/set_clock.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/death_screen.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/screen_state.h"
#include "ue_wrap/world/bad_sun.h"
#include "ue_wrap/world/profile.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::gameover_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace V  = ue_wrap::vitals;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace PN = ue_wrap::profile::name;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

using Clock = std::chrono::steady_clock;

UE_FACT_FN(kRowAward, "gameover_drill", L"save_main_C", L"progressAchievement", Declared);

constexpr int kTagAward = 1;
constexpr const wchar_t* kSunAchievement = L"badsun_0";             // what a death by the sun awards
constexpr const wchar_t* kNoSuchAchievement = L"gameover_drill_none";  // the game has no row of this name

constexpr const char* kTag = "gameover";
constexpr const char* kOpen = "[GAMEOVER-DRILL] C open";  // the guest stands under the open sky
constexpr const char* kEnd = "[GAMEOVER-DRILL] C end";    // the guest's drill is over
constexpr float kMorning = (8 * 60) / 1440.f;
constexpr float kLowHealth = 10.f;
constexpr auto kStepBound = std::chrono::seconds(300);

enum class Arm : uint8_t { Off, Guest, Alone };

// The judged player's steps, one per edge.
enum class Step : uint8_t { Ready, Stand, Sun, Death, Revive, Late, Over };

std::atomic<coop::net::Session*> g_session{nullptr};

Step              g_step = Step::Ready;
Clock::time_point g_stepAt{};      // when the step began; zero until the first step's first tick
Clock::time_point g_diedAt{};      // the death edge
bool              g_watchAsked = false, g_watchOn = false;
uint32_t          g_seenCalls = 0;       // the watched calls, the proof's among them
uint32_t          g_cleanupsAtSun = 0;   // death_screen::CleanupsEnded() when the sun lived here
bool              g_stood = false;       // a game-over sequence was seen after the death
long long         g_stoodMs = -1;        // how long after the death edge it was first seen
float             g_worldAt = -1.f;      // the world's time at the cleanup's end
std::string       g_line;                // the last judged picture
bool              g_sunBrought = false;  // the guest arm's host

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::gameover_drill);
        if (v == "guest") return Arm::Guest;
        if (v == "alone") return Arm::Alone;
        return Arm::Off;
    }();
    return a;
}

sg::Verdict OnAward(const sg::Call& c) {
    static R::ParamOffset s_achievement(L"achievement");
    ++g_seenCalls;
    const int32_t off = c.function && c.locals ? s_achievement.Of(c.function) : -1;
    if (off < 0 || !R::NameEquals(*reinterpret_cast<const R::FName*>(c.locals + off), kSunAchievement))
        return sg::Verdict::Run;
    UE_LOGI("[GAMEOVER-DRILL] achievement badsun_0 cancelled");
    return sg::Verdict::Cancel;
}

void WatchAward() {
    if (g_watchAsked || !sg::IsInstalled()) return;
    g_watchAsked = true;
    g_watchOn = sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
    UE_LOGI("[GAMEOVER-DRILL] watch: progressAchievement %s", g_watchOn ? "on" : "REFUSED");
}

// The watch is proven on the call route the mod uses: a progressAchievement of a name the game has no row for does
// nothing in the game, and the watch counts it.
bool AwardWatchLive() {
    if (!g_watchOn || !sg::IsInstalled() || !sg::IsEnabled() || !sg::NameWatchLive(kRowAward, kTagAward)) return false;
    const uint32_t before = g_seenCalls;
    if (!ue_wrap::profile::ProgressAchievement(kNoSuchAchievement, false)) return false;
    return g_seenCalls > before;
}

bool IsClient() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Client;
}

// This peer's drill is over; a guest tells the host, which ends too.
void Finish() {
    g_step = Step::Over;
    if (IsClient()) DC::Say(kEnd);
}

void Invalid(const char* why, const char* step = "") {
    RV::Say(kTag, RV::Outcome::Invalid, "%s%s", why, step);
    Finish();
}

void Fail(const char* why) {
    RV::Say(kTag, RV::Outcome::Fail, "%s", why);
    Finish();
}

void Enter(Step step) {
    g_step = step;
    g_stepAt = Clock::now();
}

const char* StepName(Step step) {
    switch (step) {
    case Step::Ready:  return "the revive arming";
    case Step::Stand:  return "the stand at the gate";
    case Step::Sun:    return "the sun living here";
    case Step::Death:  return "the death";
    case Step::Revive: return "the revive's cleanup";
    case Step::Late:   return "the second after the revive";
    case Step::Over:   return "over";
    }
    return "unnamed";
}

long long SinceDeathMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - g_diedAt).count();
}

// The sun, on the host: 08:00 and the game's own spawn. False: the drill cannot measure.
bool BringSun() {
    if (!coop::dev::set_clock::ApplyTimeFraction(kMorning)) {
        Invalid("the clock set to 08:00 was refused");
        return false;
    }
    if (!ue_wrap::bad_sun::CallSpawn()) {
        Invalid("the gamemode's Spawn Bad Sun did not run");
        return false;
    }
    UE_LOGI("[GAMEOVER-DRILL] the clock set to 08:00 and Spawn Bad Sun called");
    return true;
}

// The revive can answer a death and the spawn protection is over. The client's announce never comes on a host, whose own
// world has a test of its own.
bool Armed(void* local) {
    const bool settled = IsClient() ? coop::net_pump::IsWorldSettled() : coop::host_world_settle::Settled();
    if (!settled || coop::death_revive::ArmReadyAfterPawnMs() < 0) return false;
    bool invinc = true;
    return E::ReadMainPlayerStartInvinc(local, invinc) && !invinc;  // unreadable: not yet
}

void ReadyTick(void* local) {
    if (!Armed(local)) return;
    if (!AwardWatchLive()) { Invalid("the achievement watch is not live, so no sun is spawned"); return; }
    Enter(Step::Stand);
}

void StandTick(void* local) {
    const coop::teleport_client::ApplyArgs gate{PN::kKPPSpawnX, PN::kKPPSpawnY, PN::kKPPSpawnZ, 0.f, 0.f, 0.f};
    if (!coop::teleport_client::ApplyLocally(gate)) { Invalid("the teleport to the KPP gate did not run"); return; }
    ue_wrap::FVector at{};
    const bool read = E::TryGetActorLocation(local, at);
    UE_LOGI("[GAMEOVER-DRILL] stands at the KPP gate: read=%d (%.0f, %.0f, %.0f)", read ? 1 : 0, at.X, at.Y, at.Z);
    if (IsClient()) DC::Say(kOpen);
    else if (!BringSun()) return;
    Enter(Step::Sun);
}

void SunTick() {
    if (ue_wrap::bad_sun::CountLive(nullptr) <= 0) return;  // -1: the index could not drain, asked again
    if (!V::Write(V::Field::Health, kLowHealth)) { Invalid("health was not written"); return; }
    g_cleanupsAtSun = coop::death_screen::CleanupsEnded();
    UE_LOGI("[GAMEOVER-DRILL] the sun lives here; health written to %.0f", kLowHealth);
    Enter(Step::Death);
}

void DeathTick(void* local) {
    bool ragdoll = false, dead = false;
    if (!E::ReadMainPlayerRagdollState(local, ragdoll, dead) || !dead) return;
    g_diedAt = Clock::now();
    float health = -1.f;
    const bool read = V::Read(V::Field::Health, &health);
    UE_LOGI("[GAMEOVER-DRILL] dead: health read=%d %.1f", read ? 1 : 0, health);
    Enter(Step::Revive);
}

// What covers the view, in one line; a FAIL when it is not the player's own picture.
bool Judge(const char* when) {
    const E::ScreenState s = E::ReadScreenState();
    const bool paused = E::IsGamePaused();
    const bool pass = s.listed && s.gameOverLive == 0 && s.gameOverOnScreen == 0 && s.gameOverUnreadable == 0 &&
                      s.blackOnScreen == 0 && s.blackUnreadable == 0 &&
                      s.viewTarget.find(L"mainPlayer") != std::wstring::npos && !paused;
    char line[420];
    std::snprintf(line, sizeof(line),
                  "%s: a sequence stood %lld ms after the death; %lld ms after it listed=%d gameOver live=%d on=%d unreadable=%d "
                  "black live=%d on=%d unreadable=%d view=%ls paused=%d",
                  when, g_stoodMs, SinceDeathMs(), s.listed ? 1 : 0, s.gameOverLive, s.gameOverOnScreen, s.gameOverUnreadable,
                  s.blackLive, s.blackOnScreen, s.blackUnreadable, s.viewTarget.empty() ? L"?" : s.viewTarget.c_str(),
                  paused ? 1 : 0);
    if (!pass) { Fail(line); return false; }
    UE_LOGI("[GAMEOVER-DRILL] %s", line);
    g_line = line;
    return true;
}

// The census is read every tick here, for a drill's few seconds.
void ReviveTick() {
    const E::ScreenState s = E::ReadScreenState();
    // The sun asks once: the dead player's camera lies in the head of its own fallen body, which hides it from the sun.
    if (s.gameOverLive > 1) { Invalid("two game-over sequences stood at once over a dead player"); return; }
    if (!g_stood && s.gameOverLive == 1) {
        g_stood = true;
        g_stoodMs = SinceDeathMs();
        UE_LOGI("[GAMEOVER-DRILL] the game-over sequence stands, %lld ms after the death: on viewport=%d", g_stoodMs, s.gameOverOnScreen);
    }
    if (coop::death_screen::CleanupsEnded() <= g_cleanupsAtSun) return;
    if (!coop::death_revive::LastReviveSucceeded()) { Fail("no revive"); return; }
    if (!g_stood) { Invalid("the game-over sequence never stood"); return; }
    if (!Judge("at the cleanup's end")) return;
    if (!E::TryGetWorldTimeSeconds(g_worldAt)) { Invalid("the world's time did not read"); return; }
    Enter(Step::Late);
}

// A sequence the sun asked for before the revive is born 0.3 s after its request, by a widget's own delay, so past a second none
// can come.
void LateTick() {
    if (E::ReadScreenState().gameOverLive > 0) { Fail("a game-over sequence was born after the revive"); return; }
    if (E::IsGamePaused()) { Fail("the game is paused after the revive"); return; }
    float now = 0.f;
    if (!E::TryGetWorldTimeSeconds(now) || now < g_worldAt) { Invalid("the world's time did not read"); return; }
    if (now - g_worldAt < 1.f || !Judge("a second of the world later")) return;
    RV::Say(kTag, RV::Outcome::Pass, "%s", g_line.c_str());
    Finish();
}

// The judged player's script, the same in both arms.
void Judged(void* local) {
    if (g_stepAt == Clock::time_point{}) g_stepAt = Clock::now();
    if (Clock::now() - g_stepAt > kStepBound) { Invalid("no end in 300 s of the step: ", StepName(g_step)); return; }
    if (g_step == Step::Sun) { SunTick(); return; }
    if (g_step == Step::Revive) { ReviveTick(); return; }
    if (g_step == Step::Late) { LateTick(); return; }
    if (!local) return;
    if (g_step == Step::Ready) ReadyTick(local);
    else if (g_step == Step::Stand) StandTick(local);
    else if (g_step == Step::Death) DeathTick(local);
}

// The guest arm's host: the sun comes when the guest says it stands, and the guest's end word ends this side.
void HostOfGuestTick() {
    if (DC::SeenHas(kEnd)) { g_step = Step::Over; return; }
    if (g_sunBrought || !DC::SeenHas(kOpen)) return;
    if (!AwardWatchLive()) { Invalid("the host's achievement watch is not live, so no sun is spawned"); return; }
    g_sunBrought = BringSun();
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void Tick() {
    const Arm arm = ArmOf();
    if (arm == Arm::Off) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    WatchAward();  // every peer, judged or not
    if (g_step == Step::Over) return;
    const bool host = s->role() == coop::net::Role::Host;
    if (arm == Arm::Guest && host) { HostOfGuestTick(); return; }
    if (arm == Arm::Guest && coop::players::Registry::Get().LocalPeerId() != 1) return;
    if (arm == Arm::Alone && !host) return;
    Judged(coop::players::Registry::Get().Local());
}

void OnDisconnect() {
    // Said without Finish: a line queued here would outlive the chat's own reset, into the next session.
    if (g_step == Step::Revive || g_step == Step::Late)
        RV::Say(kTag, RV::Outcome::Fail, "the session ended before the revive was judged");
    g_session.store(nullptr, std::memory_order_release);
    g_step = Step::Ready;
    g_stepAt = {};
    g_diedAt = {};
    g_watchAsked = g_watchOn = false;
    g_seenCalls = 0;
    g_cleanupsAtSun = 0;
    g_stood = false;
    g_stoodMs = -1;
    g_worldAt = -1.f;
    g_line.clear();
    g_sunBrought = false;
}

}  // namespace coop::dev::gameover_drill
