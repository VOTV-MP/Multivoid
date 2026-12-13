#include "coop/dev/rpg_hardening_drill.h"

#include "explosion_drill_source.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/session/net_pump.h"
#include "coop/shots/rpg_sync.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_show.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <array>
#include <utility>

namespace coop::dev::rpg_hardening_drill {
namespace {

namespace D = explosion_drill::detail;
namespace E = ue_wrap::engine;
namespace S = shots::show;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr auto kArms = std::to_array<std::pair<const char*, Fault>>({
    {"registry_capacity", Fault::RegistryCapacity}, {"copy_capacity", Fault::CopyCapacity},
    {"replay_order", Fault::ReplayOrder}, {"recovery", Fault::Recovery}, {"copy_flags", Fault::CopyFlags},
    {"aim_dirty", Fault::AimDirty}, {"aim_flags", Fault::AimFlags}, {"rotation", Fault::Rotation},
    {"malformed", Fault::Malformed}, {"envelope", Fault::Envelope}, {"occupant", Fault::Occupant},
});

const auto& Arm() {
    static const auto arm = [] {
        const auto name = config::ResolveString(config_registry::rows::rpg_hardening_drill);
        for (const auto& entry : kArms)
            if (name == entry.first) return entry;
        return std::pair{"off", Fault::Off};
    }();
    return arm;
}

constexpr uint16_t kFirstSeq = 400;
constexpr uint8_t kRpg = shots::kRpgRow;
constexpr uint8_t kBolt = 4;
constexpr uint8_t kHost = 0;
constexpr uint8_t kShooter = 1;
constexpr uint32_t kReplaySample = 100;
uint16_t g_failSpawnSeq = 0;

net::ShotCuePayload Cue(uint8_t row, uint8_t shooter, uint16_t seq, const FVector& position) {
    net::ShotCuePayload cue{};
    cue.row = row;
    cue.slot = shooter;
    cue.shotSeq = seq;
    cue.origin[0] = position.X;
    cue.origin[1] = position.Y;
    cue.origin[2] = position.Z;
    cue.dir[0] = 1.f;
    return cue;
}

net::RpgRocketPose Pose(uint16_t seq, const FVector& position) {
    return {seq, {position.X, position.Y, position.Z}, {0.f, 0.f, 0.f}};
}

bool At(void* actor, const FVector& expected) {
    FVector position{};
    return actor && E::TryGetActorLocation(actor, position) &&
           D::Len({position.X - expected.X, position.Y - expected.Y, position.Z - expected.Z}) <= 1.f;
}

void Destroy(void* actor) {
    if (!actor) return;
    prop_echo_suppress::MarkIncomingDestroy(actor);
    E::DestroyActor(actor);
}

void* Spawn(void* cls, const FVector& position) {
    if (!cls) return nullptr;
    void* actor = nullptr;
    {
        prop_echo_suppress::ScopedMirrorSpawn scope;
        actor = E::BeginDeferredSpawn(cls, position, FRotator{}, /*AlwaysSpawn=*/1);
    }
    if (!actor) return nullptr;
    prop_echo_suppress::MarkMirrorSpawn(actor);
    if (E::FinishDeferredSpawn(actor, position, FRotator{})) return actor;
    Destroy(actor);
    return nullptr;
}

Verdict RegistryCapacity(const FVector& position) {
    namespace R = shots::registry;
    if (R::Size()) return Verdict::Invalid;
    void* rocket = D::ResolveClass(L"prop_rocket_C", L"/Game/objects/prop_rocket.prop_rocket_C");
    void* bolt = D::ResolveClass(L"crossbowBolt_C", L"/Game/objects/crossbowBolt.crossbowBolt_C");
    std::array<void*, R::kCap + 1> actors{};
    const auto finish = [&](Verdict verdict) {
        R::Clear();
        for (void* actor : actors) Destroy(actor);
        return verdict;
    };
    for (size_t i = 0; i < actors.size(); ++i) {
        FVector at = position;
        at.X += static_cast<float>(i) * 150.f;
        actors[i] = Spawn(i == 0 ? rocket : bolt, at);
        if (!actors[i]) return finish(Verdict::Invalid);
        R::Add(actors[i], {kHost, static_cast<uint16_t>(kFirstSeq + i), i == 0 ? kRpg : kBolt});
    }
    const bool first = R::IsLiveSeq(kFirstSeq);
    const bool ordinary = R::IsLiveSeq(kFirstSeq + 1);
    const bool newest = R::IsLiveSeq(kFirstSeq + R::kCap);
    UE_LOGI("[RPG-HARDENING] registry capacity=%zu oldest=%d ordinary=%d newest=%d", R::Size(), first, ordinary, newest);
    return finish(R::Size() == R::kCap && first && !ordinary && newest ? Verdict::Pass : Verdict::Fail);
}

Verdict CopyCapacity(const FVector& position) {
    using shots::registry::kCap;
    if (!S::Play(Cue(kRpg, kHost, kFirstSeq, position)) || !S::RpgCopyForDrill(kHost, kFirstSeq))
        return Verdict::Invalid;
    size_t added = 1;
    for (; added <= kCap; ++added) {
        auto cue = Cue(kBolt, kHost, static_cast<uint16_t>(kFirstSeq + added), position);
        cue.origin[0] += static_cast<float>(added) * 150.f;
        if (!S::Play(cue)) break;
    }
    const bool alive = S::RpgCopyForDrill(kHost, kFirstSeq) != nullptr;
    FVector translated = position;
    translated.Y += 100.f;
    S::ApplyRpgPose(kHost, kReplaySample, Pose(kFirstSeq, translated));
    const bool moved = At(S::RpgCopyForDrill(kHost, kFirstSeq), translated);
    for (size_t i = 0; i < added; ++i) {
        auto cue = Cue(i == 0 ? kRpg : kBolt, kHost, static_cast<uint16_t>(kFirstSeq + i), position);
        cue.flags = net::kShotCueSpent;
        S::Play(cue);
    }
    UE_LOGI("[RPG-HARDENING] copy admissions=%zu protected=%d moved=%d", added, alive, moved);
    if (added != kCap + 1) return Verdict::Invalid;
    return alive && moved ? Verdict::Pass : Verdict::Fail;
}

Verdict ReplayOrder(const FVector& position) {
    auto cue = Cue(kRpg, kHost, kFirstSeq, position);
    cue.flags = net::kShotCueRpgReplay;
    cue.rpgSample = kReplaySample;
    if (!S::Play(cue) || !At(S::RpgCopyForDrill(kHost, kFirstSeq), position)) return Verdict::Invalid;
    FVector translated = position;
    translated.Y += 100.f;
    const auto pose = Pose(kFirstSeq, translated);
    S::ApplyRpgPose(kHost, kReplaySample - 1, pose);
    const bool stale = At(S::RpgCopyForDrill(kHost, kFirstSeq), position);
    auto newer = cue;
    newer.rpgSample = kReplaySample + 1;
    newer.origin[1] = translated.Y;
    S::Play(newer);
    const bool replayMoved = At(S::RpgCopyForDrill(kHost, kFirstSeq), translated);
    S::Play(cue);
    const bool replayDidNotRewind = At(S::RpgCopyForDrill(kHost, kFirstSeq), translated);
    S::ApplyRpgPose(kHost, newer.rpgSample, Pose(kFirstSeq, position));
    const bool duplicate = At(S::RpgCopyForDrill(kHost, kFirstSeq), translated);
    S::ApplyRpgPose(kHost, newer.rpgSample + 1, Pose(kFirstSeq, position));
    const bool fresh = At(S::RpgCopyForDrill(kHost, kFirstSeq), position);
    cue.flags = net::kShotCueSpent;
    S::Play(cue);
    S::Play(newer);
    const bool stayedSpent = !S::RpgCopyForDrill(kHost, kFirstSeq);
    UE_LOGI("[RPG-HARDENING] replay=%u stale=%d replay_moved=%d no_rewind=%d duplicate=%d fresh=%d spent=%d",
            kReplaySample, stale, replayMoved, replayDidNotRewind, duplicate, fresh, stayedSpent);
    return stale && replayMoved && replayDidNotRewind && duplicate && fresh && stayedSpent ? Verdict::Pass : Verdict::Fail;
}

Verdict Recovery(const FVector& position) {
    auto cue = Cue(kRpg, kHost, kFirstSeq, position);
    g_failSpawnSeq = kFirstSeq;
    S::Play(cue);
    if (g_failSpawnSeq || S::RpgCopyForDrill(kHost, kFirstSeq)) return Verdict::Invalid;
    FVector translated = position;
    translated.Y += 100.f;
    S::ApplyRpgPose(kHost, kReplaySample, Pose(kFirstSeq, translated));
    void* copy = S::RpgCopyForDrill(kHost, kFirstSeq);
    const bool recovered = At(copy, translated);
    bool replaced = false;
    if (recovered) {
        Destroy(copy);
        if (S::RpgCopyForDrill(kHost, kFirstSeq)) return Verdict::Invalid;
        translated.Y += 100.f;
        S::ApplyRpgPose(kHost, kReplaySample + 1, Pose(kFirstSeq, translated));
        replaced = At(S::RpgCopyForDrill(kHost, kFirstSeq), translated);
    }
    cue.flags = net::kShotCueSpent;
    S::Play(cue);
    S::ApplyRpgPose(kHost, kReplaySample + 2, Pose(kFirstSeq, position));
    const bool terminal = !S::RpgCopyForDrill(kHost, kFirstSeq);
    UE_LOGI("[RPG-HARDENING] recovered_spawn=%d recovered_destroy=%d terminal=%d", recovered, replaced, terminal);
    return recovered && replaced && terminal ? Verdict::Pass : Verdict::Fail;
}

Verdict CopyFlags(const FVector& position) {
    auto cue = Cue(kRpg, kHost, kFirstSeq, position);
    if (!S::Play(cue)) return Verdict::Invalid;
    void* actor = S::RpgCopyForDrill(kHost, kFirstSeq);
    bool collision = false;
    if (!actor || !E::SetActorTickEnabled(actor, true) || !E::SetActorEnableCollision(actor, true) ||
        !E::SetActorSimulatePhysics(actor, true) || !E::IsActorTickEnabled(actor) ||
        !E::IsActorRootSimulatingPhysics(actor) || !D::ReadBool(actor, L"bActorEnableCollision", collision) || !collision)
        return Verdict::Invalid;
    FVector translated = position;
    translated.Y += 100.f;
    S::ApplyRpgPose(kHost, kReplaySample, Pose(kFirstSeq, translated));
    const bool readable = D::ReadBool(actor, L"bActorEnableCollision", collision);
    const bool tick = E::IsActorTickEnabled(actor);
    const bool physics = E::IsActorRootSimulatingPhysics(actor);
    const bool moved = At(actor, translated);
    cue.flags = net::kShotCueSpent;
    S::Play(cue);
    UE_LOGI("[RPG-HARDENING] after drift tick=%d physics=%d collision=%d moved=%d", tick, physics, collision, moved);
    if (!readable) return Verdict::Invalid;
    return !tick && !physics && !collision && moved ? Verdict::Pass : Verdict::Fail;
}

Verdict Occupant(const FVector& position) {
    constexpr uint8_t slot = net::kMaxPeers - 1;
    if (roster_ledger::Occupied(slot) || players::Registry::Get().LocalPeerId() == slot)
        return Verdict::Invalid;
    shots::rpg::Install();
    roster_ledger::InstallRow(slot, roster_ledger::MintPlayerNo(), 0, 1);
    auto cue = Cue(kRpg, slot, kFirstSeq, position);
    if (!S::Play(cue) || !S::RpgCopyForDrill(slot, kFirstSeq)) {
        roster_ledger::ClearRow(slot);
        return Verdict::Invalid;
    }
    roster_ledger::InstallRow(slot, roster_ledger::MintPlayerNo(), 0, 2);
    const bool retainedCopy = S::RpgCopyForDrill(slot, kFirstSeq) != nullptr;
    S::ApplyRpgPose(slot, kReplaySample, Pose(kFirstSeq, position));
    const bool oldPoseUsed = S::RpgCopyForDrill(slot, kFirstSeq) != nullptr;
    cue.flags = net::kShotCueSpent;
    S::Play(cue);
    roster_ledger::ClearRow(slot);
    UE_LOGI("[RPG-HARDENING] old occupant copy=%d old pose used=%d", retainedCopy, oldPoseUsed);
    return !retainedCopy && !oldPoseUsed ? Verdict::Pass : Verdict::Fail;
}

}  // namespace

bool Red(Fault fault) {
    if (Arm().second != fault) return false;
    static const bool enabled = config::ResolveFlag(config_registry::rows::rpg_hardening_red);
    return enabled;
}

bool FailSpawn(uint16_t seq) {
    if (!g_failSpawnSeq || g_failSpawnSeq != seq) return false;
    g_failSpawnSeq = 0;
    return true;
}

void Tick(net::Session& session) {
    const auto& [name, fault] = Arm();
    static bool done = false;
    if (fault == Fault::Off || done || !session.running()) return;
    const bool onHost = fault == Fault::RegistryCapacity || fault == Fault::Malformed || fault == Fault::Envelope;
    if (onHost ? (session.role() != net::Role::Host || !session.IsSlotWorldReady(kShooter)) :
                 (session.role() != net::Role::Client || !net_pump::IsWorldSettled())) return;
    FVector position{};
    if (!E::TryGetActorLocation(players::Registry::Get().Local(), position)) return;
    position.Z += 2000.f;
    done = true;
    Verdict verdict = Verdict::Invalid;
    switch (fault) {
    case Fault::RegistryCapacity: verdict = RegistryCapacity(position); break;
    case Fault::CopyCapacity: verdict = CopyCapacity(position); break;
    case Fault::ReplayOrder: verdict = ReplayOrder(position); break;
    case Fault::Recovery: verdict = Recovery(position); break;
    case Fault::CopyFlags: verdict = CopyFlags(position); break;
    case Fault::AimDirty:
    case Fault::AimFlags:
        verdict = shots::rpg::DrillAim(Red(Fault::AimDirty), Red(Fault::AimFlags)) ? Verdict::Pass : Verdict::Fail;
        break;
    case Fault::Rotation: verdict = shots::rpg::DrillRocketRotation(Red(fault)) ? Verdict::Pass : Verdict::Fail; break;
    case Fault::Malformed: verdict = net::CheckRpgPacketForDrill(Red(fault)); break;
    case Fault::Envelope: verdict = shots::judge::CheckRpgEnvelopeForDrill(); break;
    case Fault::Occupant: verdict = Occupant(position); break;
    default: break;
    }
    if (verdict == Verdict::Pass) UE_LOGI("[RPG-HARDENING] PASS arm=%s", name);
    else if (verdict == Verdict::Fail) UE_LOGW("[RPG-HARDENING] FAIL arm=%s", name);
    else UE_LOGW("[RPG-HARDENING] INVALID arm=%s", name);
}

}  // namespace coop::dev::rpg_hardening_drill
