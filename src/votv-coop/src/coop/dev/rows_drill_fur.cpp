// coop/dev/rows_drill_fur.cpp -- see rows_drill_fur_internal.h.

#include "rows_drill_fur_internal.h"  // what the murder kerfur's steps share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/creatures/murderfur_hunt.h"
#include "coop/dev/spawn_npc.h"
#include "coop/player/player_damage.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/profile.h"

#include <windows.h>

namespace coop::dev::rows_drill::detail::fur {
namespace {

namespace ST = coop::dev::drill_stage;
namespace PD = coop::player_damage;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowAward, "rows_drill", L"save_main_C", L"progressAchievement", Declared);
constexpr int kTagAward = 0x52465541;  // 'RFUA'
constexpr wchar_t kNoSuchAchievement[] = L"rows_drill_none";  // the game has no row of this name

bool g_awardWatched = false, g_awardHeld = false;  // game thread
uint32_t g_awardCalls = 0;

sg::Verdict OnAward(const sg::Call&) {
    ++g_awardCalls;
    return g_awardHeld ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// What the host has read of the kerfur's attacks. Game thread only.
struct Hunt {
    std::vector<Attack> attacks;
    bool attacking = false;  // `anim` at the last reading
    bool heal = false;       // the host heals after each reading
    float health = -1.f;     // as the last reading left it
};
Hunt g_hunt;

float DistCm(void* a, void* b) {
    FVector x{}, y{};
    return a && b && E::TryGetActorLocation(a, x) && E::TryGetActorLocation(b, y) ? Cm(x, y) : -1.f;
}

}  // namespace

void* One() {
    const std::vector<void*> all = InstancesOf(kFurCls);
    return all.empty() ? nullptr : all.front();
}

Kerfur Read() {
    Kerfur out;
    const std::vector<void*> all = InstancesOf(kFurCls);
    out.count = static_cast<int>(all.size());
    if (all.empty()) return out;
    void* const k = all.front();
    ReadBool(k, L"active", out.active);
    ReadBool(k, L"anim", out.attacking);
    ReadBool(k, L"targetPlayer", out.hunting);
    ReadInt(k, L"stage", out.stage);
    if (void* const body = Property(k, L"physicsImpact")) ReadFloatAt(body, L"health", out.health);
    return out;
}

void Spike::Take(void* kerfur) {
    void* const spike = Property(kerfur, L"Billboard");
    void* const arrow = Property(kerfur, L"Arrow");
    FVector scale{};
    ue_wrap::FRotator aim{};
    if (!spike || !arrow || !E::TryGetComponentWorldScale(spike, scale) || scale.Z < top ||
        !E::TryGetComponentRelativeRotation(arrow, aim))
        return;
    top = scale.Z;
    yaw = aim.Yaw;
    pitch = aim.Pitch;
}

void* StandGrave(void* ahead) {
    ue_wrap::asset_load::LoadObjectByPath(kDigPath);
    FVector at{};
    return ST::PlaceAhead(ahead, 1200.f, at) ? coop::dev::spawn_npc::SpawnAt(kDigCls, at) : nullptr;
}

bool Dig(void* grave) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(grave), L"digOut"));
    return f.valid() && ue_wrap::Call(grave, f);
}

uint32_t Holes() {
    uint32_t n = 0;
    for (void* const prop : InstancesOf(kHoleCls))
        if (IsThing(prop, kHoleCls, kHoleItem)) ++n;
    return n;
}

bool DigThrough(const ue_wrap::CachedObjRef& grave, int* lastStep) {
    for (int i = 1; i <= kDigSteps; ++i) {
        bool dug = false;
        TU::OnGT([&] {
            void* const g = grave.Get();
            dug = g && Dig(g);
            if (dug && i == kDigSteps && lastStep) ReadInt(g, L"step", *lastStep);
        });
        if (!dug || !ST::Frames(20)) {
            TU::Invalid("the grave's dig %d did not run", i);
            return false;
        }
    }
    return true;
}

bool HoldAchievements() {
    if (!g_awardWatched) g_awardWatched = sg::IsInstalled() && sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
    if (!g_awardWatched || !sg::IsEnabled() || !sg::NameWatchLive(kRowAward, kTagAward)) return false;
    g_awardHeld = true;
    const uint32_t before = g_awardCalls;
    return ue_wrap::profile::ProgressAchievement(kNoSuchAchievement, false) && g_awardCalls > before;
}

void ReleaseAchievements() { g_awardHeld = false; }

void Forget() { g_hunt = Hunt{}; }
void HealHost() { g_hunt.heal = true; }
const std::vector<Attack>& Attacks() { return g_hunt.attacks; }

void Sample() {
    void* const k = One();
    const float health = Health();
    const bool fell = g_hunt.health >= 0.f && health >= 0.f && health < g_hunt.health - 0.5f;
    if (g_hunt.heal) TU::Heal();
    g_hunt.health = Health();
    if (!k) {
        g_hunt.attacking = false;
        return;
    }
    bool anim = false;
    ReadBool(k, L"anim", anim);
    if (anim && !g_hunt.attacking) {
        Attack a;
        a.at = ::GetTickCount64();
        a.slot = coop::murderfur_hunt::HuntedSlot(k);
        a.refused = PD::RefusedDamage();
        a.delivered = PD::DeliveredCount();
        a.hostCm = DistCm(k, Me());
        a.guestCm = DistCm(k, ST::Puppet());
        g_hunt.attacks.push_back(a);
        UE_LOGI("rows: fur attack %zu: hunts slot %d, host %.0f cm, guest %.0f cm, hits sent %u",
                g_hunt.attacks.size(), a.slot, a.hostCm, a.guestCm, a.delivered);
    }
    g_hunt.attacking = anim;
    if (g_hunt.attacks.empty()) return;
    Attack& a = g_hunt.attacks.back();
    a.spike.Take(k);
    a.hurtHost = a.hurtHost || fell;
}

bool Ask(const std::string& command, int seconds, std::string& text) {
    const int n = TU::Send(command);
    if (TU::Await(n, seconds, text, [] { return false; }, [] { TU::OnGT(Sample); }) == TU::Answer::Ok) return true;
    TU::Invalid("'%hs' got no answer", command.c_str());  // dropped when a verdict is already said
    return false;
}

bool TwoAttacks(uint64_t since, Attack& first, Attack& second) {
    return Wait("two attacks of the kerfur", 300, [&] {
        const std::vector<Attack>& all = Attacks();
        size_t i = 0;
        while (i < all.size() && all[i].at <= since) ++i;
        if (all.size() < i + 2) return false;
        first = all[i];
        second = all[i + 1];
        return true;
    });
}

bool Move(void* (*of)(), float cm) {
    bool moved = false;
    TU::OnGT([&] {
        Body b;
        if (void* const k = One()) b.ref.Set(k);
        moved = BringTo(b, of(), cm);
    });
    if (!moved) TU::Invalid("the kerfur could not be moved");
    return moved;
}

}  // namespace coop::dev::rows_drill::detail::fur
