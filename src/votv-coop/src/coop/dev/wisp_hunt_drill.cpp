// coop/dev/wisp_hunt_drill.cpp -- see coop/dev/wisp_hunt_drill.h.

#include "coop/dev/wisp_hunt_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/wisp_attack_sync.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/spawn_npc.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/actors/wisp.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <chrono>
#include <cmath>
#include <cstdint>

namespace coop::dev::wisp_hunt_drill {
namespace {

namespace CR = ue_wrap::class_resolve;
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace V = ue_wrap::vitals;
namespace W = ue_wrap::wisp;
using coop::players::PuppetLife;

constexpr const char* kTag = "wisphunt";
constexpr const char* kPreyTag = "wisphunt-prey";
constexpr uint8_t kPrey = 1;
constexpr uint64_t kStandMs = 10000;   // slot 1 in the world this long before the wisp
constexpr uint64_t kHuntMs = 60000;    // the wisp is 9 m away and sees it
constexpr uint64_t kGoneMs = 10000;    // after the grab, which is 3.5 s
constexpr uint64_t kPreyMs = 90000;    // slot 1 in its world: the stand and the hunt above, and some

enum class Step : uint8_t { Await, Hunt, Grabbed, Over };

struct Run {
    Step step = Step::Await;
    uint64_t since = 0, nextSay = 0;
    void* wisp = nullptr;
    int32_t idx = -1;
    uint32_t grabs = 0;   // the lane's count when the wisp came
    float hostHp = 0.f, path = 0.f;
    ue_wrap::FVector last{};
    bool grabbed = false, hurt = false;
};
Run g_run;

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void Go(Step step) {
    g_run.step = step;
    g_run.since = NowMs();
}

// Whether a wisp was made that sees slot 1.
bool Stage(void* host, void* prey) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(prey, at) || !V::Read(V::Field::Health, &g_run.hostHp)) return false;
    CR::ResolveClass(L"killerwisp_C", CR::AnyFamily(), CR::Load::Immediate);
    for (const float ring : {900.f, 700.f}) {
        for (const ue_wrap::FVector& p : coop::director::ReachableStandpoints(host, at, ring, 12, 100.f)) {
            const ue_wrap::FVector born{p.X, p.Y, p.Z + 60.f};
            if (ue_wrap::trace::LineBlockedStatDyn(host, born, at) != 0) continue;
            coop::wisp_attack_sync::DevPickFirst(kPrey);
            g_run.wisp = coop::dev::spawn_npc::SpawnAt(L"killerwisp_C", born);
            if (!g_run.wisp || !E::TryGetActorLocation(g_run.wisp, g_run.last)) return false;
            g_run.idx = R::InternalIndexOf(g_run.wisp);
            UE_LOGI("[WHUNT] a killer wisp %.0f cm from slot 1, %.0f from the host (health %.1f)",
                    W::DistanceTo(g_run.wisp, prey), W::DistanceTo(g_run.wisp, host), g_run.hostHp);
            return true;
        }
    }
    return false;
}

const char* Aim(void* target, void* host) {
    if (!target) return "none";
    if (target == host) return "the host";
    return coop::players::Registry::Get().IsPuppet(target) ? "a client" : "other";
}

void Judge(bool killed, bool gone) {
    const bool spared = !g_run.grabbed && !g_run.hurt;
    RV::Say(kTag, killed && spared && gone ? RV::Outcome::Pass : RV::Outcome::Fail,
            "slot 1 %s, the host %s, the wisp %s; it walked %.0f cm", killed ? "taken" : "NEVER reached",
            spared ? "spared" : g_run.grabbed ? "GRABBED" : "HURT",
            !killed ? "had no kill to go after" : gone ? "gone 10 s after" : "STILL there 10 s after",
            static_cast<double>(g_run.path));
    Go(Step::Over);
}

void HostTick(coop::net::Session& session) {
    auto& reg = coop::players::Registry::Get();
    void* const host = reg.Local();
    const PuppetLife life = reg.LifeOf(kPrey);
    void* const prey = life == PuppetLife::None ? nullptr : coop::puppet_drive::Puppet(kPrey).GetActor();
    if (!host) return;
    const uint64_t now = NowMs();
    if (g_run.step == Step::Await) {
        if (!session.IsSlotWorldReady(kPrey) || !prey || life != PuppetLife::Alive) {
            g_run.since = 0;
            return;
        }
        if (!g_run.since) g_run.since = now;
        if (now - g_run.since < kStandMs) return;
        if (Stage(host, prey)) {
            g_run.grabs = static_cast<uint32_t>(coop::wisp_attack_sync::Read().grabsRelayed);
            Go(Step::Hunt);
        } else {
            RV::Say(kTag, RV::Outcome::Invalid, "no NavMesh point about slot 1 sees it, or no wisp was made there");
            Go(Step::Over);
        }
        return;
    }

    const bool live = R::IsLiveByIndex(g_run.wisp, g_run.idx);
    W::State st;
    ue_wrap::FVector at{};
    if (live && W::ReadState(g_run.wisp, st) && E::TryGetActorLocation(g_run.wisp, at)) {
        g_run.path += std::hypot(at.X - g_run.last.X, at.Y - g_run.last.Y);   // the plane: the lift is no walk
        g_run.last = at;
    }
    if (live && now >= g_run.nextSay) {
        g_run.nextSay = now + 1000;
        UE_LOGI("[WHUNT] the wisp walked %.0f cm, to slot 1 %.0f, to the host %.0f, target %s, try=%d grab=%d",
                g_run.path, prey ? W::DistanceTo(g_run.wisp, prey) : -1.f,
                W::DistanceTo(g_run.wisp, host), Aim(st.target, host), st.tryGrab ? 1 : 0, st.grab ? 1 : 0);
    }

    switch (g_run.step) {
    case Step::Hunt: {
        float hp = g_run.hostHp;
        V::Read(V::Field::Health, &hp);
        if (st.grab) g_run.grabbed = true;   // the graph's own grab is of the host alone
        if (hp < g_run.hostHp - 1.f) g_run.hurt = true;
        if (coop::wisp_attack_sync::Read().grabsRelayed != g_run.grabs) {
            UE_LOGI("[WHUNT] slot 1 was taken %.1f s after the wisp came", static_cast<double>(now - g_run.since) / 1000.0);
            Go(Step::Grabbed);
        } else if (now - g_run.since >= kHuntMs) {
            Judge(false, false);
        }
        break;
    }
    case Step::Grabbed:
        if (now - g_run.since >= kGoneMs) Judge(true, !live);
        break;
    default: break;
    }
}

// SLOT 1: its own game's death.
void PreyTick(void* local) {
    if (!local || !coop::net_pump::IsWorldSettled()) return;
    if (!g_run.since) g_run.since = NowMs();
    bool ragdoll = false, dead = false;
    if (E::ReadMainPlayerRagdollState(local, ragdoll, dead) && dead) {
        RV::Say(kPreyTag, RV::Outcome::Pass, "slot 1 died %.1f s into its world",
                static_cast<double>(NowMs() - g_run.since) / 1000.0);
        Go(Step::Over);
    } else if (NowMs() - g_run.since >= kPreyMs) {
        RV::Say(kPreyTag, RV::Outcome::Fail, "slot 1 did NOT die");
        Go(Step::Over);
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::wisp_hunt_drill);
    if (!on || !session || g_run.step == Step::Over || !session->connected()) return;
    auto& reg = coop::players::Registry::Get();
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (reg.LocalPeerId() == kPrey) PreyTick(reg.Local());
}

void OnDisconnect() { g_run = Run{}; }

}  // namespace coop::dev::wisp_hunt_drill
