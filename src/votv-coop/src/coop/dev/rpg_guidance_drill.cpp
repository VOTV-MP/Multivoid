// coop/dev/rpg_guidance_drill.cpp -- see coop/dev/rpg_guidance_drill.h.
#include "coop/dev/rpg_guidance_drill.h"
#include "coop/dev/rpg_hardening_drill.h"

#include "explosion_drill_source.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/world_ready_answer.h"
#include "coop/shots/shot_fire_body.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_show.h"
#include "coop/shots/shot_counters.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/rpg.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

namespace coop::dev::rpg_guidance_drill {
namespace {
namespace E = ue_wrap::engine;
namespace D = explosion_drill::detail;
namespace Gate = world_ready_answer::dev;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;
using ue_wrap::FRotator;
enum class Mode { Off, Flight, Red, Manual };
Mode Config() {
    static const Mode mode = [] {
        const auto v = config::ResolveString(config_registry::rows::rpg_guidance_drill);
        if (v == "flight") return Mode::Flight;
        if (v == "red") return Mode::Red;
        if (v == "manual") return Mode::Manual;
        return Mode::Off;
    }();
    return mode;
}

enum class Step { Start, Gear, Load, Catch, Fire, Fly, Retire, Aim, Press, Move, Release, Off, Done };
constexpr const char* kStepNames[] = {"start", "gear", "load", "catch", "fire", "fly", "retire",
                                      "aim",   "press", "move", "release", "off", "done"};
static_assert(std::size(kStepNames) == static_cast<size_t>(Step::Done) + 1);
constexpr uint64_t kStepBoundMs = 180000;
constexpr const char* kTag = "rpg-flight";

// Why the guest stops. Both peers read this table: the guest says the line, with no shot number since it may not know one
// yet, and the host looks for each.
enum class Why : uint8_t {
    CopyUnreadable, RocketTransform, ReplayBirth, SampleRegression, ParticleUnreadable, LaserReadback, PoseAfterSpent, Count,
};
struct Reason { RV::Outcome outcome; const char* text; };
constexpr Reason kReasons[] = {
    {RV::Outcome::Invalid, "copy unreadable"},
    {RV::Outcome::Fail, "rocket transform"},
    {RV::Outcome::Fail, "expected replay birth"},
    {RV::Outcome::Fail, "sample regression"},
    {RV::Outcome::Invalid, "mirror particle unreadable"},
    {RV::Outcome::Fail, "laser readback"},
    {RV::Outcome::Fail, "pose after SPENT"},
};
static_assert(std::size(kReasons) == static_cast<size_t>(Why::Count));
std::string Line(const Reason& r) {
    return std::string(r.outcome == RV::Outcome::Fail ? "rpg-test-fail " : "rpg-test-invalid ") + r.text;
}
struct Run {
    Step step = Step::Start;
    uint16_t shot = 0;
    uint32_t lastSample = 0;
    FVector birth{}, firstLaser{};
    unsigned poses = 0, laserStep = 0;
    net::RpgRocketPose delayed{};
    uint32_t delayedSample = 0;
    FRotator launch{};
    bool held = false, replaySeen = false, flightSeen = false;
    Step timed = Step::Start;  // HOST: the step the bound is counting, and since when
    uint64_t sinceMs = 0;
};
Run g;
bool g_host = false;
bool g_said = false;  // HOST: the verdict is said; a later session starts no second run
constexpr auto kNormal = L"prop_funGun_rpg_C";
float Distance(const FVector& a, const FVector& b) {
    return D::Len({a.X-b.X, a.Y-b.Y, a.Z-b.Z});
}
std::string Mark(const char* phase) {
    return std::string("rpg-test-") + phase + "-" + std::to_string(g.shot);
}
// This peer's run is over; the verdict is the host's.
void End(RV::Outcome outcome, const char* why) {
    UE_LOGW("[RPG-DRILL] %s %s shot=%u", outcome == RV::Outcome::Fail ? "FAIL" : "INVALID", why, unsigned(g.shot));
    g.step = Step::Done;
    if (g_host && Measuring()) {
        RV::Say(kTag, outcome, "%s", why);
        g_said = true;
    }
}
void Invalid(const char* why) { End(RV::Outcome::Invalid, why); }
// A reading of the copy stopped the run: the guest says which, for the host's verdict.
void Stop(Why why) {
    const Reason& r = kReasons[static_cast<size_t>(why)];
    End(r.outcome, r.text);
    if (!g_host) drill_chat::Say(Line(r));
}
// HOST: the guest's stop, read from its line. True when it ended the run.
bool GuestStopped() {
    for (const Reason& r : kReasons) {
        if (!drill_chat::SeenHas(Line(r))) continue;
        End(r.outcome, r.text);
        return true;
    }
    return false;
}
bool Load(void* gun, int& ammo) {
    int max = 0;
    return D::ReadInt(gun, L"maxMagazine_primary", max) && max > 0 &&
           D::WriteInt(gun, L"ammo_primary", max) && D::ReadInt(gun, L"ammo_primary", ammo) && ammo == max;
}
void InspectFlight(void* actor, uint16_t seq, void* ctx) {
    if (g.shot != seq) return;
    FVector p{};
    if (E::TryGetActorLocation(actor, p)) *static_cast<float*>(ctx) = Distance(g.birth, p);
}
void Retire(void* actor, uint16_t seq, void* ctx) {
    if (seq == g.shot) *static_cast<bool*>(ctx) = E::SetActorLifeSpan(actor, .05f);
}
void Aim(void* player, float pitch, float yaw) {
    E::SetControlRotation(E::GetController(player), {pitch, yaw, 0.f});
}
bool OpenDirection(void* player, void* gun, FRotator& launch) {
    const FVector eye = E::GetCameraLocation();
    constexpr float radians = .01745329252f, range = 30000.f;
    constexpr uint8_t objects[]{0,1,3};
    void* ignore[]{player,gun};
    float best = 0;
    for (float pitch : {87.f,65.f,35.f,15.f,0.f}) {
        for (int yaw = -90; yaw < 270; yaw += 30) {
            const float cp = std::cos(pitch*radians);
            const FVector end{eye.X + range*cp*std::cos(yaw*radians), eye.Y + range*cp*std::sin(yaw*radians),
                              eye.Z + range*std::sin(pitch*radians)};
            ue_wrap::trace::Hit hit{};
            if (!ue_wrap::trace::LineHitForObjects(player,eye,end,objects,3,ignore,2,&hit)) return false;
            const float clear = hit.blocked ? Distance(eye,hit.point) : range;
            if (clear > best) { best = clear; launch = {pitch,static_cast<float>(yaw),0.f}; }
            if (!hit.blocked) break;
        }
        if (best >= range) break;
    }
    UE_LOGI("[RPG-DRILL] free path cm=%.0f pitch=%.0f yaw=%.0f",best,launch.Pitch,launch.Yaw);
    return best > 2500.f;
}

}

bool Measuring() { return Config() == Mode::Flight || Config() == Mode::Red; }
bool Red() { return Config() == Mode::Red; }
void Reset() {
    if (Config() == Mode::Off) return;
    Gate::Forget(1);
    if (g.held) D::Unguard();
    g = {};
}

void OwnSample(const net::RpgPoseBody& pose) {
    for (int i = 0; i < pose.count; ++i) {
        const auto& r = pose.rockets[i];
        UE_LOGI("[RPG-DRILL] source shot=%u sample=%u xyz=%.3f,%.3f,%.3f rot=%.3f,%.3f,%.3f",
                unsigned(r.shotSeq), pose.sample, r.pos[0],r.pos[1],r.pos[2],r.rot[0],r.rot[1],r.rot[2]);
    }
    if (pose.laserState == net::RpgLaser::On)
        UE_LOGI("[RPG-DRILL] source laser=%.3f,%.3f,%.3f", pose.laser[0],pose.laser[1],pose.laser[2]);
}

bool HoldForSpent(uint8_t shooter, uint32_t sample, const net::RpgRocketPose& pose) {
    if (shooter != 0 || !g.flightSeen || g.delayedSample || g.shot != pose.shotSeq) return false;
    g.delayed = pose;
    g.delayedSample = sample;
    return true;
}

void AfterSpent(uint8_t shooter, uint16_t seq) {
    if (shooter != 0 || !g.delayedSample || seq != g.shot || g.step == Step::Done) return;
    const auto spawned = shots::GetCounters().showsSpawned;
    const unsigned poses = g.poses;
    shots::show::ApplyRpgPose(shooter,g.delayedSample,g.delayed);
    if (shots::GetCounters().showsSpawned != spawned || g.poses != poses) return Stop(Why::PoseAfterSpent);
    UE_LOGI("[RPG-DRILL] spent shot=%u delivered=%u spawned=0 moved=0", unsigned(seq),g.delayedSample);
    drill_chat::Say(Mark("spent"));
}

void ObserveRocket(void* actor, uint16_t seq, uint32_t sample, bool replay, const FVector& wanted,
                   const FRotator& facing) {
    if (g.step == Step::Done) return;
    FVector p{};
    FRotator r{};
    if (!E::TryGetActorLocation(actor, p) || !E::TryGetActorRotation(actor, r)) return Stop(Why::CopyUnreadable);
    UE_LOGI("[RPG-DRILL] copy shot=%u sample=%u replay=%d xyz=%.3f,%.3f,%.3f rot=%.3f,%.3f,%.3f",
            unsigned(seq), sample, int(replay), p.X,p.Y,p.Z,r.Pitch,r.Yaw,r.Roll);
    g.shot = seq;
    const auto angle = [](float a, float b) { return std::abs(ue_wrap::NormalizeAxis(a-b)); };
    if (!(Distance(p, wanted) <= 1.f && angle(r.Pitch,facing.Pitch) <= .5f &&
          angle(r.Yaw,facing.Yaw) <= .5f && angle(r.Roll,facing.Roll) <= .5f)) return Stop(Why::RocketTransform);
    if (!g.replaySeen) {
        if (!replay) return Stop(Why::ReplayBirth);
        g.replaySeen = true;
        g.lastSample = sample;
        g.birth = p;
        return;
    }
    if (replay || sample <= g.lastSample) return Stop(Why::SampleRegression);
    g.lastSample = sample;
    if (++g.poses >= 8 && !g.flightSeen && Distance(p, g.birth) > 150.f) {
        g.flightSeen = true;
        drill_chat::Say(Mark("flight"));
    }
}

void ObserveAim(void* launcher, bool wanted, const FVector& target) {
    if (g.step == Step::Done || !g.flightSeen) return;
    void* comp = ue_wrap::rpg::AimParticle(launcher);
    bool active = false, shown = false, hidden = false;
    FVector p{};
    if (!comp || !D::ReadBool(comp, L"bIsActive", active) || !E::ReadComponentVisible(comp, shown) ||
        !E::ReadComponentHiddenInGame(comp, hidden) || !E::TryGetComponentLocation(comp, p))
        return Stop(Why::ParticleUnreadable);
    const bool visible = active && shown && !hidden;
    UE_LOGI("[RPG-DRILL] mirror visible=%d active=%d shown=%d hidden=%d laser=%.3f,%.3f,%.3f",
            int(visible),int(active),int(shown),int(hidden),p.X,p.Y,p.Z);
    // Cascade can keep bIsActive set until the remaining particles finish.
    if (shown != wanted || hidden == wanted || (wanted && (!active || !(Distance(p,target) <= 1.f))))
        return Stop(Why::LaserReadback);
    if (wanted && !g.laserStep) {
        g.firstLaser = p;
        g.laserStep = 1;
        drill_chat::Say(Mark("laser"));
    } else if (wanted && g.laserStep == 1 && Distance(g.firstLaser,p) > 75.f) {
        g.laserStep = 2;
        drill_chat::Say(Mark("moved"));
    } else if (!wanted && g.laserStep == 2) {
        UE_LOGI("[RPG-DRILL] laser off after movement shot=%u", unsigned(g.shot));
        drill_chat::Say(Mark("off"));
        g.laserStep = 3;
    }
}

void Tick(net::Session& session) {
    rpg_hardening_drill::Tick(session);
    if (Config() == Mode::Off || !session.running() || g.step == Step::Done || g_said) return;
    const bool manual = Config() == Mode::Manual;
    const bool host = session.role() == net::Role::Host;
    g_host = host;
    if (!manual && !host) return;
    if (!manual) {
        if (drill_chat::PollDue() && GuestStopped()) return;
        const uint64_t now = net::NowMs();
        if (g.step != g.timed || !g.sinceMs) {
            g.timed = g.step;
            g.sinceMs = now;
        } else if (now - g.sinceMs > kStepBoundMs) {
            const std::string why = std::string("step ") + kStepNames[static_cast<size_t>(g.step)] + " waited past 180 s";
            return Invalid(why.c_str());
        }
    }
    const auto* cls = host ? kNormal : drill_hand::kRapidCls;
    void* player = players::Registry::Get().Local();
    if (!player) return;
    switch (g.step) {
    case Step::Start:
        if (!manual) Gate::HoldSlot(1, true);
        g.step = Step::Gear;
        break;
    case Step::Gear:
        if (manual ? !(host ? session.IsSlotWorldReady(1) : net_pump::IsWorldSettled()) : !Gate::Caught(1)) return;
        g.held = true;
        if (D::Guard(manual) || !D::ResolveClass(cls, host ? L"/Game/objects/prop_funGun_rpg.prop_funGun_rpg_C" : drill_hand::kRapidPath) ||
            !drill_hand::TakeIntoHandNow(host ? L"fungun_rpg" : drill_hand::kRapidRow, cls)) return Invalid("equip");
        g.step = Step::Load;
        break;
    case Step::Load: {
        void* gun = D::HeldOf(player, cls);
        if (!gun) return;
        int ammo = 0;
        if (!Load(gun, ammo)) return Invalid("load");
        UE_LOGI("[RPG-DRILL] equipped role=%s class=%ls ammo=%d", host ? "host" : "client", cls, ammo);
        g.step = manual ? Step::Done : Step::Catch;
        break;
    }
    case Step::Catch:
        if (!Gate::Caught(1)) return;
        if (!OpenDirection(player,D::HeldOf(player,cls),g.launch)) return Invalid("no flight corridor");
        Aim(player, g.launch.Pitch, g.launch.Yaw);
        UE_LOGI("[RPG-DRILL] aiming generation=%u",session.peerGenerationForSlot(1));
        g.step = Step::Fire;
        break;
    case Step::Fire: {
        if (std::abs(ue_wrap::NormalizeAxis(E::GetCameraRotation().Pitch)-g.launch.Pitch) > 3.f) return;
        shots::Install(&session);
        void* gun = D::HeldOf(player, cls);
        int ammo = 0;
        const auto before = shots::LastSeq();
        if (!gun || !Load(gun,ammo) || !E::TryGetActorLocation(player,g.birth) ||
            !D::CallHandVerb(gun,player,L"playerHandUse_LMB") || !D::CallHandVerb(gun,player,L"playerHandRelease_LMB"))
            return Invalid("shot fixture");
        g.shot = shots::LastSeq();
        if (!g.shot || g.shot == before) return Invalid("fire body did not open");
        UE_LOGI("[RPG-DRILL] fired shot=%u generation=%u ready=%d", unsigned(g.shot),session.peerGenerationForSlot(1),
                int(session.IsSlotWorldReady(1)));
        g.step = Step::Fly;
        break;
    }
    case Step::Fly: {
        float travelled = 0;
        if (!shots::registry::IsLiveSeq(g.shot)) return Invalid("rocket ended before admission");
        shots::registry::VisitFlyingRpgs(&InspectFlight, &travelled);
        if (travelled < 600.f) return;
        if (!Gate::Caught(1) || session.IsSlotWorldReady(1)) return Invalid("join no longer held");
        UE_LOGI("[RPG-DRILL] admit shot=%u generation=%u distance=%.1f", unsigned(g.shot),session.peerGenerationForSlot(1),travelled);
        Gate::Release(1);
        Gate::Tick(session);
        if (!session.IsSlotWorldReady(1)) return Invalid("deferred world-ready not answered");
        g.step = Step::Retire;
        break;
    }
    case Step::Retire: {
        if (!drill_chat::SeenHas(Mark("flight"))) return;
        bool retired = false;
        shots::registry::VisitFlyingRpgs(&Retire, &retired);
        if (!retired) return Invalid("rocket missing at retirement");
        g.step = Step::Aim;
        break;
    }
    case Step::Aim:
        if (!drill_chat::SeenHas(Mark("spent"))) return;
        Aim(player,-38.f,0.f);
        g.step = Step::Press;
        break;
    case Step::Press:
        if (std::abs(ue_wrap::NormalizeAxis(E::GetCameraRotation().Pitch)+38.f) > 2.f) return;
        if (!D::CallHandVerb(D::HeldOf(player,cls),player,L"playerHandUse_RMB")) return Invalid("aim press");
        g.step = Step::Move;
        break;
    case Step::Move:
        if (!drill_chat::SeenHas(Mark("laser"))) return;
        Aim(player,-23.f,95.f);
        g.step = Step::Release;
        break;
    case Step::Release: {
        if (!drill_chat::SeenHas(Mark("moved"))) return;
        void* gun = D::HeldOf(player,cls);
        bool aimed = false;
        if (!gun || !D::ReadBool(gun,L"isAim",aimed) || !aimed) return Invalid("aim not held before release");
        const bool released = D::CallHandVerb(gun,player,L"playerHandRelease_RMB");
        if (!D::ReadBool(gun,L"isAim",aimed)) return Invalid("aim unreadable after release");
        UE_LOGI("[RPG-DRILL] RMB release called=%d aim=%d",int(released),int(aimed));
        const bool toggle = aimed;
        if (toggle && (!D::CallHandVerb(gun,player,L"playerHandUse_RMB") ||
                       !D::ReadBool(gun,L"isAim",aimed) || aimed)) return Invalid("second RMB press did not turn off aim");
        UE_LOGI("[RPG-DRILL] aim off shot=%u verb=%s",unsigned(g.shot),toggle ? "second press" : "release");
        g.step = Step::Off;
        break;
    }
    case Step::Off:
        if (!drill_chat::SeenHas(Mark("off"))) return;
        RV::Say(kTag, RV::Outcome::Pass, "the guest's copy flew as the rocket did and its laser went off after it moved");
        g_said = true;
        g.step = Step::Done;
        break;
    case Step::Done: break;
    }
}
}
