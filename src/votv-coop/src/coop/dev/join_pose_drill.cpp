// coop/dev/join_pose_drill.cpp -- see coop/dev/join_pose_drill.h.

#include "coop/dev/join_pose_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

namespace coop::dev::join_pose_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "join_pose";
constexpr int32_t kClumps      = 1500;     // one per 0.2 s: 300 s, so slot 2 joins during it
constexpr int kFalling         = 10;       // live clumps that say the rain is falling
constexpr uint64_t kPassMs     = 15000;    // an ordinary join's first pose comes 3 to 5 s after its world-ready
constexpr uint64_t kGiveUpMs   = 45000;
constexpr uint64_t kBoundMs    = 280000;   // the wait for either join

enum class Step : uint8_t { Arm, Join, Pose, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::join_pose_drill) == "rain";
    return on;
}
void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }

int Clumps() {
    int n = 0;
    for (void* o : R::FindObjectsByClass(L"prop_garbageClump_C"))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}

void End(RV::Outcome o, const char* why, uint64_t ms) {
    const int n = Clumps();
    if (o != RV::Outcome::Invalid && n < kFalling) { o = RV::Outcome::Invalid; why = "the rain had ended"; }
    UE_LOGI("[JOINPOSE] %s (%llu ms, %d clumps live)", why, static_cast<unsigned long long>(ms), n);
    RV::Say(kVerdict, o, "%s (%llu ms, %d clumps live)", why, static_cast<unsigned long long>(ms), n);
    Next(Step::Done);
}

// A flesh rain as the day cycle's hour pulse spawns it, with a longer count `i` of the clumps it drops.
bool BeginRain() {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/event_fleshRain.event_fleshRain_C");
    const int32_t off = cls ? R::FindPropertyOffset(cls, L"i") : -1;
    void* const rain = off >= 0 ? E::BeginDeferredSpawn(cls, ue_wrap::FVector{}, ue_wrap::FRotator{}, /*collision=*/0) : nullptr;
    if (!rain || !E::FinishDeferredSpawn(rain, ue_wrap::FVector{}, ue_wrap::FRotator{})) return false;
    std::memcpy(static_cast<uint8_t*>(rain) + off, &kClumps, sizeof(kClumps));
    return true;
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || s->role() != coop::net::Role::Host || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    const uint64_t in = ::GetTickCount64() - g_stepMs;
    switch (g_step) {
    case Step::Arm:
        if (in > kBoundMs) return End(RV::Outcome::Invalid, "slot 1 never came in", in);
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1)) return;
        if (s->IsSlotWorldReady(2)) return End(RV::Outcome::Invalid, "slot 2 was in before the rain", in);
        if (!BeginRain()) return End(RV::Outcome::Invalid, "no rain could be begun", in);
        UE_LOGI("[JOINPOSE] a rain of %d clumps begun, waiting for slot 2", kClumps);
        return Next(Step::Join);
    case Step::Join:
        if (in > kBoundMs) return End(RV::Outcome::Invalid, "slot 2 never came in", in);
        if (!s->IsSlotWorldReady(2)) return;
        UE_LOGI("[JOINPOSE] slot 2 world-ready, %d clumps live", Clumps());
        if (Clumps() < kFalling) return End(RV::Outcome::Invalid, "no rain was falling at slot 2's world-ready", in);
        return Next(Step::Pose);
    case Step::Pose: {
        if (!s->IsSlotWorldReady(2)) return End(RV::Outcome::Invalid, "slot 2 left", in);
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(2);
        if (rp && rp->valid() && rp->HasPose())
            return End(in <= kPassMs ? RV::Outcome::Pass : RV::Outcome::Fail, "slot 2's first pose after its world-ready", in);
        if (in > kGiveUpMs) End(RV::Outcome::Fail, "slot 2 sent no pose", in);
        return;
    }
    default:
        return;
    }
}

void OnDisconnect() {
    g_step = Step::Arm;
    g_stepMs = 0;
}

}  // namespace coop::dev::join_pose_drill
