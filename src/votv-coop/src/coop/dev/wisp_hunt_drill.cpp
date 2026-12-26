// coop/dev/wisp_hunt_drill.cpp -- see coop/dev/wisp_hunt_drill.h.

#include "coop/dev/wisp_hunt_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/wisp_attack_sync.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/spawn_npc.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/revive_protection.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/actors/wisp.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/profile.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>

namespace coop::dev::wisp_hunt_drill {
namespace {

namespace CR = ue_wrap::class_resolve;
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace V = ue_wrap::vitals;
namespace W = ue_wrap::wisp;
namespace WA = coop::wisp_attack_sync;
namespace sg = ue_wrap::script_gate;
using coop::players::PuppetLife;

UE_FACT_FN(kRowAward, "wisp_hunt_drill", L"save_main_C", L"progressAchievement", Declared);

constexpr const char* kTag = "wisphunt";
constexpr int kTagAward = 0x57484154;                            // 'WHAT'
constexpr const wchar_t* kNoSuchAchievement = L"wisp_hunt_none";  // the game has no row of this name
constexpr uint8_t kPrey = 1;
constexpr uint64_t kBoundMs = 90000;     // a wait that ends on no event says INVALID after this
constexpr uint32_t kComingScans = 15;    // the graph's own seconds after the pick
constexpr float kNearerCm = 100.f;       // a wisp that comes is this much nearer by then
constexpr float kBesideCm = 500.f;       // answer_off: the host this close to slot 1
constexpr uint64_t kEdgeMs = 500;        // the lane reads a life a little before this drill does
constexpr uint64_t kBesideStoodMs = 1000;  // the least a wisp must have stood by that slot inside its protection
constexpr uint64_t kBesideTryMs = 400;   // between two looks for a place by the slot that came back
constexpr float kBesideDriftCm = 5.f;    // the kept wisp is put back once it is this far from its place
constexpr int kBesideAsks = 30;          // the lane's chances to pick, one a tick, that decide the kept wisp's end

enum class Arm : uint8_t { Off, Hunt, MoveOff, AnswerOff, HoldOff, Host, Alone, Two, ProtectOff };
enum class Step : uint8_t { Await, Running, Over };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::wisp_hunt_drill);
        return v == "hunt"         ? Arm::Hunt
               : v == "move_off"   ? Arm::MoveOff
               : v == "answer_off" ? Arm::AnswerOff
               : v == "hold_off"   ? Arm::HoldOff
               : v == "host"       ? Arm::Host
               : v == "alone"      ? Arm::Alone
               : v == "two"        ? Arm::Two
               : v == "protect_off" ? Arm::ProtectOff
                                   : Arm::Off;
    }();
    return arm;
}

// Whether the host is the one the graph hunts in this arm.
bool HostIsPrey() { return CurrentArm() == Arm::Host || CurrentArm() == Arm::Alone; }
// Whether the arm goes on after slot 1's return: another wisp stands by it inside its protection.
bool AsksProtection() { return CurrentArm() == Arm::Two || CurrentArm() == Arm::ProtectOff; }
bool TwoWisps() { return AsksProtection() || CurrentArm() == Arm::HoldOff; }

struct Wisp {
    void* actor = nullptr;
    int32_t idx = -1;
    bool Live() const { return actor && R::IsLiveByIndex(actor, idx); }
};

struct Run {
    Step step = Step::Await;
    uint64_t since = 0, nextSay = 0, aliveAt = 0;  // the last awaited event; the hunted one's return from death
    Wisp wisps[2], beside;              // the arm's own; the one made by slot 1 after its return
    WA::Counters base{};                // the lane's counts when the wisps came
    uint32_t awardsBase = 0, relays = 0, scansAtPick = 0;
    float hostHp = 0.f, distAtPick = 0.f;
    int aliveTicks = 0;
    uint32_t picksAtAlive = 0;          // the lane's picks when the hunted one came back
    uint64_t nextBeside = 0, besideMadeAt = 0;
    ue_wrap::FVector besideAt{};        // where slot 1 stood at the last look
    ue_wrap::FVector besideStands{};    // the place that wisp is kept at
    int besideSees = 0, besideBlind = 0;  // ticks in a row past the protection: slot 1 in its sight and not picked, or not
    uint64_t nextBesideSay = 0;
    bool picked = false, comingJudged = false, died = false, killed = false;
};
Run g_run;

bool g_watchTried = false, g_watched = false, g_proven = false;
uint32_t g_awards = 0, g_seenCalls = 0;

uint64_t NowMs() { return ::GetTickCount64(); }
void Event() { g_run.since = NowMs(); }

void End(RV::Outcome outcome, const char* what) {
    RV::Say(kTag, outcome, "%s", what);
    g_run.step = Step::Over;
}
void Pass(const char* what) { End(RV::Outcome::Pass, what); }
void Fail(const char* what) { End(RV::Outcome::Fail, what); }
void Invalid(const char* what) { End(RV::Outcome::Invalid, what); }

// Every wisp death this run causes is cancelled and counted: a rig game plays on the real profile.
sg::Verdict OnAward(const sg::Call& c) {
    static R::ParamOffset s_achievement(L"achievement");
    ++g_seenCalls;
    const int32_t off = c.function && c.locals ? s_achievement.Of(c.function) : -1;
    if (off < 0 || !R::NameEquals(*reinterpret_cast<const R::FName*>(c.locals + off), L"kwispDeath")) return sg::Verdict::Run;
    ++g_awards;
    UE_LOGI("[WHUNT] achievement kwispDeath cancelled (#%u)", g_awards);
    return sg::Verdict::Cancel;
}

bool WatchAward() {
    if (!g_watchTried) {
        if (!sg::IsInstalled()) return false;
        g_watchTried = true;
        g_watched = sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
        if (!g_watched) Invalid("the watch on progressAchievement was refused");
    }
    return g_watched;
}

// Proven on the call route the mod uses: a name the game has no row for does nothing, and the watch counts it.
bool ProveWatch() {
    if (g_proven) return true;
    if (!sg::IsEnabled() || !sg::NameWatchLive(kRowAward, kTagAward)) return false;
    const uint32_t before = g_seenCalls;
    g_proven = ue_wrap::profile::ProgressAchievement(kNoSuchAchievement, false) && g_seenCalls > before;
    return g_proven;
}

// As the dead body drill's: the slot is in the world and its join is over.
bool PastJoin(coop::net::Session& s, int slot) {
    return s.IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) &&
           !coop::join_window_baseline::IsLateWindowOpen(slot);
}

// Whether the arm's players stand ready for the wisp.
bool Ready(coop::net::Session& session, void* host) {
    if (HostIsPrey()) {
        bool invinc = true;
        if (coop::death_revive::ArmReadyAfterPawnMs() < 0 || !E::ReadMainPlayerStartInvinc(host, invinc) || invinc)
            return false;
    }
    if (CurrentArm() == Arm::Alone) return true;
    if (!PastJoin(session, kPrey) || coop::players::Registry::Get().LifeOf(kPrey) != PuppetLife::Alive) return false;
    const coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(kPrey);
    if (puppet.IsRagdollDisplayed()) return false;
    if (CurrentArm() != Arm::AnswerOff) return true;
    ue_wrap::FVector a{}, b{};
    return E::TryGetActorLocation(host, a) && E::TryGetActorLocation(puppet.GetActor(), b) &&
           std::hypot(a.X - b.X, a.Y - b.Y) <= kBesideCm;
}

// A wisp made on a ring about `hunted`, who stands at `at`, where it sees them by its own test from where it stands once made,
// not from the point asked for: one that does not goes at once. The first ring with one wins.
bool MakeWispSeeing(void* host, void* hunted, const ue_wrap::FVector& at, std::initializer_list<float> rings, Wisp* out,
                    int wanted) {
    int made = 0;
    for (const float ring : rings) {
        for (const ue_wrap::FVector& p : coop::director::ReachableStandpoints(host, at, ring, 12, 100.f, &at.Z)) {
            const ue_wrap::FVector born{p.X, p.Y, p.Z + 60.f};
            if (ue_wrap::trace::LineBlockedStatDyn(host, born, at) != 0) continue;
            Wisp& w = out[made];
            w.actor = coop::dev::spawn_npc::SpawnAt(L"killerwisp_C", born);
            if (!w.actor) return false;
            ue_wrap::trace::Hit wall{};
            if (!ue_wrap::wisp::CanReach(w.actor, hunted, wall)) {
                E::DestroyActor(w.actor);
                w = Wisp{};
                continue;
            }
            w.idx = R::InternalIndexOf(w.actor);
            ue_wrap::FVector stands{};
            const bool read = E::TryGetActorLocation(w.actor, stands);
            UE_LOGI("[WHUNT] a killer wisp %.0f cm from the hunted one, %.0f cm under the point asked for (health of the host %.1f)",
                    std::hypot(born.X - at.X, born.Y - at.Y), read ? born.Z - stands.Z : -1.f, g_run.hostHp);
            if (++made == wanted) return true;
        }
    }
    return false;
}

// Whether the arm's wisps were made where they see the hunted one.
bool Stage(void* host, void* hunted) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(hunted, at) || !V::Read(V::Field::Health, &g_run.hostHp)) return false;
    CR::ResolveClass(L"killerwisp_C", CR::AnyFamily(), CR::Load::Immediate);
    const Arm arm = CurrentArm();
    if (arm != Arm::Alone) WA::DevPickFirst(HostIsPrey() ? coop::players::kPeerIdHost : kPrey);
    if (TwoWisps()) WA::DevNeverPick(coop::players::kPeerIdHost);
    WA::DevSetReds(arm == Arm::AnswerOff, arm == Arm::MoveOff, arm == Arm::HoldOff);
    const int wanted = TwoWisps() ? 2 : 1;
    g_run.base = WA::Read();
    g_run.awardsBase = g_awards;
    return MakeWispSeeing(host, hunted, at, {900.f, 700.f}, g_run.wisps, wanted);
}

// Slot 1 is back, at its bed, far from the arm's wisps: one more is made by it, once its shown body has settled there.
void StandOneBeside(void* host, void* prey, uint64_t now) {
    if (g_run.beside.actor || !prey || now < g_run.nextBeside) return;
    g_run.nextBeside = now + kBesideTryMs;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(prey, at)) return;
    const bool settled = std::hypot(at.X - g_run.besideAt.X, at.Y - g_run.besideAt.Y) < 100.f;
    g_run.besideAt = at;
    if (!settled || !MakeWispSeeing(host, prey, at, {700.f, 500.f, 300.f}, &g_run.beside, 1)) return;
    if (E::TryGetActorLocation(g_run.beside.actor, g_run.besideStands)) g_run.besideMadeAt = NowMs();
}

// The wisp by slot 1 stays where it sees it until it is picked for: with nobody to hunt the graph walks it to a random point
// within 150 m, and out there no pick is owed.
void KeepBeside(void* prey, uint64_t now) {
    void* const wisp = g_run.beside.actor;
    if (!g_run.besideMadeAt || !g_run.beside.Live() || WA::Read().picks != g_run.picksAtAlive) return;
    ue_wrap::FVector at{};
    const bool read = E::TryGetActorLocation(wisp, at);
    const ue_wrap::FVector& place = g_run.besideStands;
    const float drift = read ? std::hypot(std::hypot(at.X - place.X, at.Y - place.Y), at.Z - place.Z) : -1.f;
    if (read && drift > kBesideDriftCm) E::SetActorLocation(wisp, place);

    ue_wrap::trace::Hit wall{};
    const bool sees = prey && W::CanReach(wisp, prey, wall);
    if (now - g_run.aliveAt > coop::revive_protection::kReviveWindowMs + kEdgeMs) {
        g_run.besideSees = sees ? g_run.besideSees + 1 : 0;
        g_run.besideBlind = sees ? 0 : g_run.besideBlind + 1;
    }
    if (now < g_run.nextBesideSay) return;
    g_run.nextBesideSay = now + 1000;
    W::State st;
    const bool known = W::ReadState(wisp, st);
    UE_LOGI("[WHUNT] the wisp by slot 1: %.0f cm off, %.0f cm from its place, %s %ls, target %s, "
            "try=%d grab=%d killed=%d harmless=%d",
            prey ? W::DistanceTo(wisp, prey) : -1.f, drift, sees ? "sees it" : "does not see it, behind",
            !sees && wall.actor ? R::ClassNameOf(wall.actor).c_str() : L"",
            !known || !st.target ? "none" : st.target == prey ? "slot 1" : "other", known && st.tryGrab ? 1 : 0,
            known && st.grab ? 1 : 0, known && st.killed ? 1 : 0, known && st.harmless ? 1 : 0);
}

const char* Aim(void* target, void* host) {
    if (!target) return "none";
    if (target == host) return "the host";
    return coop::players::Registry::Get().IsPuppet(target) ? "a client" : "other";
}

// True once, when the wisp has had its pick for the graph's own fifteen seconds and is no nearer.
bool DoesNotCome(const W::State& st, void* wisp, void* prey, uint32_t scans) {
    if (!g_run.picked) {
        if (!prey || st.target != prey) return false;
        g_run.picked = true;
        g_run.distAtPick = W::DistanceTo(wisp, prey);
        g_run.scansAtPick = scans;
        Event();
        return false;
    }
    if (g_run.comingJudged || g_run.relays || scans - g_run.scansAtPick < kComingScans) return false;
    g_run.comingJudged = true;
    const float now = W::DistanceTo(wisp, prey);
    UE_LOGI("[WHUNT] %u scans after the pick: to slot 1 %.0f cm, %.0f at the pick", kComingScans, now, g_run.distAtPick);
    return g_run.distAtPick - now < kNearerCm;
}

struct Seen {
    bool live = false, grabbed = false, hurt = false, again = false;  // the first wisp; the host; the hunted one is back
    W::State st{};
};

// The arm's own PASS and FAIL, at the event that decides them.
void Judge(const Seen& s, void* prey) {
    const WA::Counters c = WA::Read();
    const uint32_t reach = c.reachAnswers - g_run.base.reachAnswers;
    const uint32_t scans = c.scanCancels - g_run.base.scanCancels;
    const bool asked = g_awards != g_run.awardsBase;
    switch (CurrentArm()) {
    case Arm::Hunt:
        if (s.grabbed) Fail("hunt: the graph grabbed the host");
        else if (s.hurt) Fail("hunt: the host's health went down");
        else if (g_run.relays > 1) Fail("hunt: slot 1 was relayed twice");
        else if (s.live && DoesNotCome(s.st, g_run.wisps[0].actor, prey, c.scanCancels)) Fail("hunt: the wisp does not come");
        else if (!s.again) return;
        else if (s.live) Fail("hunt: slot 1 lives again and the wisp is still there");
        else if (g_run.relays != 1) Fail("hunt: slot 1 died and lived without the lane's grab");
        else if (!reach) Fail("hunt: the reach question was never answered");
        else Pass("hunt: slot 1 was taken once, died and lives, the wisp is gone and the host was spared");
        return;
    case Arm::MoveOff:
        if (g_run.relays) Pass("move_off: the wisp came without the lane's walk");
        else if (s.live && DoesNotCome(s.st, g_run.wisps[0].actor, prey, c.scanCancels)) Fail("move_off: the wisp does not come");
        return;
    case Arm::AnswerOff:
        if (s.grabbed) Fail("answer_off: the graph grabbed the host");
        else if (s.hurt) Fail("answer_off: the host's health went down");
        else if (s.again && g_run.relays) Pass("answer_off: the host was spared without the answer");
        return;
    case Arm::Two:
    case Arm::ProtectOff: {
        if (s.grabbed) return Fail("two: the graph grabbed the host");
        if (!g_run.aliveAt) {
            if (g_run.relays > 1) Fail("two: a second relay before slot 1 lived again");
            return;
        }
        if (!g_run.relays) return Fail("two: slot 1 died and lived without the lane's grab");
        const uint64_t back = NowMs() - g_run.aliveAt;
        const bool over = back + kEdgeMs >= coop::revive_protection::kReviveWindowMs;
        const bool stood = g_run.besideMadeAt && g_run.besideMadeAt - g_run.aliveAt + kEdgeMs + kBesideStoodMs <=
                                                     coop::revive_protection::kReviveWindowMs;
        if (c.picks != g_run.picksAtAlive) {
            if (!over) Fail("two: slot 1 was picked inside its protection");
            else if (!stood || !g_run.beside.Live())
                Invalid("two: slot 1 was picked, and no wisp had stood by it inside its protection");
            else Pass("two: one relay until slot 1 lived again, no pick inside its protection, and one after it");
        } else if (over && !stood) {
            Invalid("two: no wisp stood by slot 1 inside its protection");
        } else if (over && !g_run.beside.Live()) {
            Invalid("two: the wisp by slot 1 is gone before any pick");
        } else if (g_run.besideSees >= kBesideAsks) {
            Fail("two: slot 1's protection is over, the wisp by it sees it, and it is not picked");
        } else if (g_run.besideBlind >= kBesideAsks) {
            Invalid("two: slot 1's protection is over and the wisp kept by it does not see it");
        }
        return;
    }
    case Arm::HoldOff:
        if (g_run.relays > 1) Fail("hold_off: a second relay");
        return;
    case Arm::Host:
        if (s.st.killed) g_run.killed = true;
        if (g_run.relays) Fail("host: slot 1 was relayed");
        else if (!s.live && !asked) Fail("host: the wisp was gone before kwispDeath was asked");
        else if (!s.again) return;
        else if (s.live) {
            if (++g_run.aliveTicks > 2) Fail("host: the host lives again and the wisp is still there two ticks later");
        } else if (!g_run.killed) Fail("host: the host died and lived without the graph's kill");
        else Pass("host: the graph killed the host, asked kwispDeath, and the wisp went when he lived again");
        return;
    case Arm::Alone:
        if (s.st.killed) g_run.killed = true;
        if (reach || scans) Fail("alone: the lane answered or cancelled something with no guest");
        else if (!s.again) return;
        else if (g_run.killed && asked) Pass("alone: the graph killed the host, asked kwispDeath, and he lives again");
        else Fail("alone: the host lived again without the graph's kill and its kwispDeath");
        return;
    case Arm::Off: return;
    }
}

void Running(void* host) {
    auto& reg = coop::players::Registry::Get();
    const PuppetLife life = reg.LifeOf(kPrey);
    void* const prey = life == PuppetLife::None ? nullptr : coop::puppet_drive::Puppet(kPrey).GetActor();
    const uint64_t now = NowMs();
    const uint32_t relays = WA::Read().grabsRelayed - g_run.base.grabsRelayed;
    if (relays != g_run.relays) {
        g_run.relays = relays;
        Event();
        UE_LOGI("[WHUNT] relay #%u to slot 1", relays);
    }

    Seen s;
    for (const Wisp& w : g_run.wisps) {
        W::State st;
        if (!w.Live() || !W::ReadState(w.actor, st)) continue;
        if (st.grab) s.grabbed = true;  // the graph's own grab is of the host alone
        if (&w == &g_run.wisps[0]) {
            s.live = true;
            s.st = st;
        }
    }
    float hp = g_run.hostHp;
    V::Read(V::Field::Health, &hp);
    s.hurt = hp < g_run.hostHp - 1.f;

    bool ragdoll = false, hostDead = false;
    const bool hostRead = E::ReadMainPlayerRagdollState(host, ragdoll, hostDead);
    const bool dead = HostIsPrey() ? hostRead && hostDead : life == PuppetLife::Dead;
    const bool alive = HostIsPrey() ? hostRead && !hostDead && hp > 0.f : life == PuppetLife::Alive;
    if (dead && !g_run.died) {
        g_run.died = true;
        Event();
        UE_LOGI("[WHUNT] the hunted one is dead");
    }
    s.again = g_run.died && alive;
    if (s.again && !g_run.aliveAt) {
        g_run.aliveAt = now;
        g_run.picksAtAlive = WA::Read().picks;
        if (CurrentArm() == Arm::ProtectOff) WA::DevSetReds(false, false, true);
        Event();
        UE_LOGI("[WHUNT] the hunted one lives again");
    }

    const Wisp& first = g_run.wisps[0];
    if (s.live && now >= g_run.nextSay) {
        g_run.nextSay = now + 1000;
        UE_LOGI("[WHUNT] to slot 1 %.0f cm, to the host %.0f, target %s, try=%d grab=%d killed=%d",
                prey ? W::DistanceTo(first.actor, prey) : -1.f, W::DistanceTo(first.actor, host), Aim(s.st.target, host),
                s.st.tryGrab ? 1 : 0, s.st.grab ? 1 : 0, s.st.killed ? 1 : 0);
    }

    if (AsksProtection() && g_run.aliveAt) {
        StandOneBeside(host, prey, now);
        KeepBeside(prey, now);
    }
    Judge(s, prey);
    if (g_run.step == Step::Running && now - g_run.since > kBoundMs) {
        Invalid(g_run.aliveAt ? "the hunted one lives again and nothing more came in 90 s"
                : g_run.died  ? "the hunted one never lived again"
                              : "the hunted one was not taken in 90 s");
    }
}

void HostTick(coop::net::Session& session) {
    if (!coop::host_world_settle::Settled()) return;
    void* const host = coop::players::Registry::Get().Local();
    if (!host) return;
    if (!g_run.since) Event();
    if (g_run.step == Step::Running) {
        Running(host);
        return;
    }
    if (!ProveWatch() || !Ready(session, host)) {
        if (NowMs() - g_run.since > kBoundMs) Invalid("the stage was not ready: the watch, the host or slot 1");
        return;
    }
    void* const hunted = HostIsPrey() ? host : coop::puppet_drive::Puppet(kPrey).GetActor();
    if (!Stage(host, hunted)) {
        Invalid("no NavMesh point sees the hunted one, or no wisp made there does");
        return;
    }
    g_run.step = Step::Running;
    Event();
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (CurrentArm() == Arm::Off || !session || g_run.step == Step::Over) return;
    const bool alone = CurrentArm() == Arm::Alone;
    if (!alone && !session->connected()) return;
    if (!WatchAward()) return;
    if (session->role() != coop::net::Role::Host) {
        // A guest only keeps its own profile clean.
        if (coop::net_pump::IsWorldSettled()) ProveWatch();
        return;
    }
    if (alone && session->connected()) {
        Invalid("alone: a peer is connected");
        return;
    }
    HostTick(*session);
}

void OnDisconnect() {
    if (g_run.step == Step::Running) Invalid("the session ended before the verdict");
    g_run = Run{};
}

}  // namespace coop::dev::wisp_hunt_drill
