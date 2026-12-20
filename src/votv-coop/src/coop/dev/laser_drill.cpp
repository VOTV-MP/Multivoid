// coop/dev/laser_drill.cpp -- see coop/dev/laser_drill.h.

#include "coop/dev/laser_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/served_player.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::laser_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace SG = ue_wrap::script_gate;

constexpr const char* kVerdict = "laser";
constexpr const char* kHead    = "[LASER-DRILL] ";
constexpr uint64_t kHuntMs     = 30000;    // the bunny hunts slot 1 this long
constexpr uint32_t kSettle     = 120;      // ticks from the host's end word to the client's read
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::laser_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Hunt, Await, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
ue_wrap::CachedObjRef g_bunny;   // HOST

// CLIENT: the local player's addDamage runs that the host's delivery made.
UE_FACT_FN(kRowAddDamage, "laser_drill", L"mainPlayer_C", L"addDamage", Declared);
constexpr int kTagDamage = 0x4C415344;   // 'LASD'
uint32_t g_delivered = 0;
SG::Verdict OnDamagePre(const SG::Call& c) {
    if (c.object && coop::players::Registry::Get().IsLocal(c.object) && coop::player_hit::InApply()) ++g_delivered;
    return SG::Verdict::Run;
}

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }

void EndBunny() {
    if (void* b = g_bunny.Get()) E::DestroyActor(b);
    g_bunny.Reset();
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    EndBunny();
    Next(Step::Done);
}

void Stamp(void* /*ctx*/, void* actor) { ue_wrap::spawner_stamp::Stamp(R::ClassOf(actor), actor); }

void HostTick(coop::net::Session* s) {
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready")) return;
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        ue_wrap::FVector c{}, h{};
        if (!rp || !rp->valid() || !rp->HasPose() || !E::TryGetActorLocation(rp->GetActor(), c) ||
            !E::TryGetActorLocation(coop::players::Registry::Get().Local(), h)) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the client's puppet never had a pose");
            return;
        }
        float dx = c.X - h.X, dy = c.Y - h.Y;
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d < 50.f) { dx = 1.f; dy = 0.f; } else { dx /= d; dy /= d; }
        void* const b = ue_wrap::item_spawn::Spawn(L"superHolyShitAngryBunny_C",
                                                   ue_wrap::FVector{c.X + dx * 800.f, c.Y + dy * 800.f, c.Z + 300.f}, &Stamp);
        if (!b) return HostEnds(RV::Outcome::Invalid, "the angry bunny did not spawn");
        g_bunny.Set(b);
        UE_LOGI("%shost: an angry bunny 8 m past slot 1 (element %u)", kHead, coop::world_actor_sync::HostEnrollExSpawn(b));
        Next(Step::Hunt);
        return;
    }
    case Step::Hunt: {
        void* const b = g_bunny.Get();
        if (!b) return HostEnds(RV::Outcome::Invalid, "the bunny went before its hunt ended");
        // Its hunt keeps a target until another is 3 m nearer, and the players start together: served slot 1, it keeps it.
        if (coop::served_player::ServedSlot(b) != 1) coop::served_player::Serve(b, 1, coop::served_player::kPlayerPawn);
        if (::GetTickCount64() - g_stepMs < kHuntMs) return;
        EndBunny();
        DC::Say(std::string(kHead) + "host end");
        Next(Step::Await);
        return;
    }
    case Step::Await: {
        std::string rest;
        if (DC::SeenRestOf(std::string(kHead) + "c1 hits=", &rest)) {
            const unsigned long hits = std::strtoul(rest.c_str(), nullptr, 10);
            return HostEnds(hits > 0 ? RV::Outcome::Pass : RV::Outcome::Fail,
                            "slot 1 took " + std::to_string(hits) + " delivered hits from the host's bunny");
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
        return;
    }
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (!SG::WatchName(kRowAddDamage, kTagDamage, &OnDamagePre, nullptr)) {
            DC::Say(std::string(kHead) + "c1 watch refused");
            Next(Step::Done);
            return;
        }
        DC::Say(std::string(kHead) + "c1 ready");
        Next(Step::Await);
        return;
    }
    if (g_step != Step::Await || !DC::SeenHas(std::string(kHead) + "host end") || ++g_ticks < kSettle) return;
    UE_LOGI("%sclient: %u delivered hits", kHead, g_delivered);
    DC::Say(std::string(kHead) + "c1 hits=" + std::to_string(g_delivered));
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    EndBunny();
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
}

}  // namespace coop::dev::laser_drill
