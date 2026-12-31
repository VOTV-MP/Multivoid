// coop/dev/rpg_hardening_drill.cpp -- see coop/dev/rpg_hardening_drill.h. Arms on the host: registry_capacity, malformed,
// envelope, pose_step, and laser_reach's judgement; on a client: the show copies' arms, the aim and rotation arms, the
// occupant arm, and laser_reach's forged poses. A verdict is read off the real path the arm drove; a bound says INVALID.
#include "coop/dev/rpg_hardening_drill.h"

#include "explosion_drill_source.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/session_rpg.h"
#include "coop/player/hit_judge.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/shots/rpg_sync.h"
#include "coop/shots/shot_fire_body.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_show.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/rpg.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <array>
#include <atomic>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::rpg_hardening_drill {
namespace {

namespace D = explosion_drill::detail;
namespace E = ue_wrap::engine;
namespace S = shots::show;
namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr auto kArms = std::to_array<std::pair<const char*, Fault>>({
    {"registry_capacity", Fault::RegistryCapacity}, {"copy_capacity", Fault::CopyCapacity},
    {"replay_order", Fault::ReplayOrder}, {"recovery", Fault::Recovery}, {"copy_flags", Fault::CopyFlags},
    {"backoff", Fault::Backoff}, {"aim_dirty", Fault::AimDirty}, {"aim_flags", Fault::AimFlags},
    {"rotation", Fault::Rotation}, {"malformed", Fault::Malformed}, {"envelope", Fault::Envelope},
    {"pose_step", Fault::PoseStep}, {"laser_reach", Fault::LaserReach}, {"occupant", Fault::Occupant},
});

const char* NameOf(Fault fault) {
    for (const auto& entry : kArms)
        if (entry.second == fault) return entry.first;
    return "off";
}

// The listed arms, in order; an unknown name is said and skipped.
const std::vector<Fault>& Listed() {
    static const std::vector<Fault> arms = [] {
        std::vector<Fault> out;
        const std::string list = config::ResolveString(config_registry::rows::rpg_hardening_drill);
        size_t at = 0;
        while (at <= list.size()) {
            const size_t end = list.find(',', at);
            const std::string name = list.substr(at, end == std::string::npos ? std::string::npos : end - at);
            bool known = false;
            for (const auto& entry : kArms)
                if (name == entry.first) out.push_back(entry.second), known = true;
            if (!known && !name.empty()) UE_LOGW("[RPG-HARDENING] unknown arm '%s'", name.c_str());
            if (end == std::string::npos) break;
            at = end + 1;
        }
        return out;
    }();
    return arms;
}

bool RedOn() {
    static const bool enabled = config::ResolveFlag(config_registry::rows::rpg_hardening_red);
    return enabled;
}

std::atomic<uint8_t> g_current{static_cast<uint8_t>(Fault::Off)};

bool OnHost(Fault fault) {
    return fault == Fault::RegistryCapacity || fault == Fault::Malformed || fault == Fault::Envelope ||
           fault == Fault::PoseStep;
}

// Each arm's shots are numbered from its own base, so a record an earlier arm left spent names none of them.
uint16_t g_firstSeq = 400;
constexpr uint8_t kRpg = shots::kRpgRow;
constexpr uint8_t kBolt = 4;
constexpr uint8_t kHost = 0;
constexpr uint8_t kShooter = 1;
constexpr uint32_t kReplaySample = 100;
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kOwedBoundMs = 180000;  // HOST: from its own last arm, for the guest's
constexpr const char* kTag = "rpg-hardening";
constexpr size_t kFaults = static_cast<size_t>(Fault::Occupant) + 1;
constexpr auto kRocketCls = L"prop_rocket_C";
constexpr auto kRocketPath = L"/Game/objects/prop_rocket.prop_rocket_C";
constexpr auto kLauncherCls = L"prop_funGun_rpg_C";
constexpr auto kLauncherPath = L"/Game/objects/prop_funGun_rpg.prop_funGun_rpg_C";

uint16_t g_failSpawnSeq = 0;
uint16_t g_failMoveSeq = 0;
int g_failMoves = 0;
int g_failAimWrites = 0;
int g_failRotationReads = 0;

// The running arm's state across ticks (backoff, laser_reach).
struct Run {
    uint64_t startMs = 0, waitMs = 0;
    int step = 0, sent = 0;
    unsigned legitTaken = 0, forgedRefused = 0;
    bool legitRefused = false, forgedTaken = false, guarded = false;
};
Run g_run;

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

float Distance(const FVector& a, const FVector& b) { return D::Len({a.X - b.X, a.Y - b.Y, a.Z - b.Z}); }

bool At(void* actor, const FVector& expected) {
    FVector position{};
    return actor && E::TryGetActorLocation(actor, position) && Distance(position, expected) <= 1.f;
}

void Destroy(void* actor) {
    if (!actor) return;
    prop_echo_suppress::MarkIncomingDestroy(actor);
    E::DestroyActor(actor);
}

void* Spawn(void* cls, const FVector& position, const FRotator& rotation = {}) {
    if (!cls) return nullptr;
    void* actor = nullptr;
    {
        prop_echo_suppress::ScopedMirrorSpawn scope;
        actor = E::BeginDeferredSpawn(cls, position, rotation, /*AlwaysSpawn=*/1);
    }
    if (!actor) return nullptr;
    prop_echo_suppress::MarkMirrorSpawn(actor);
    if (E::FinishDeferredSpawn(actor, position, rotation)) return actor;
    Destroy(actor);
    return nullptr;
}

void Spend(uint8_t row, uint8_t shooter, uint16_t seq, const FVector& position) {
    auto cue = Cue(row, shooter, seq, position);
    cue.flags = net::kShotCueSpent;
    S::Play(cue);
}

FVector Shifted(const FVector& p, float dx, float dy) { return {p.X + dx, p.Y + dy, p.Z}; }

Verdict RegistryCapacity(const FVector& position) {
    namespace R = shots::registry;
    if (R::Size()) return Verdict::Invalid;
    void* rocket = D::ResolveClass(kRocketCls, kRocketPath);
    void* bolt = D::ResolveClass(L"crossbowBolt_C", L"/Game/objects/crossbowBolt.crossbowBolt_C");
    std::array<void*, R::kCap + 1> actors{};
    const auto finish = [&](Verdict verdict) {
        R::Clear();
        for (void* actor : actors) Destroy(actor);
        return verdict;
    };
    for (size_t i = 0; i < actors.size(); ++i) {
        actors[i] = Spawn(i == 0 ? rocket : bolt, Shifted(position, static_cast<float>(i) * 150.f, 0.f));
        if (!actors[i]) return finish(Verdict::Invalid);
        R::Add(actors[i], {kHost, static_cast<uint16_t>(g_firstSeq + i), i == 0 ? kRpg : kBolt});
    }
    const bool first = R::IsLiveSeq(g_firstSeq);
    const bool ordinary = R::IsLiveSeq(g_firstSeq + 1);
    const bool newest = R::IsLiveSeq(g_firstSeq + R::kCap);
    UE_LOGI("[RPG-HARDENING] registry capacity=%zu oldest=%d ordinary=%d newest=%d", R::Size(), first, ordinary, newest);
    return finish(R::Size() == R::kCap && first && !ordinary && newest ? Verdict::Pass : Verdict::Fail);
}

Verdict CopyCapacity(const FVector& position) {
    using shots::registry::kCap;
    if (!S::Play(Cue(kRpg, kHost, g_firstSeq, position)) || !S::RpgCopyForDrill(kHost, g_firstSeq))
        return Verdict::Invalid;
    size_t added = 1;
    for (; added <= kCap; ++added) {
        auto cue = Cue(kBolt, kHost, static_cast<uint16_t>(g_firstSeq + added), position);
        cue.origin[0] += static_cast<float>(added) * 150.f;
        if (!S::Play(cue)) break;
    }
    const bool alive = S::RpgCopyForDrill(kHost, g_firstSeq) != nullptr;
    const FVector translated = Shifted(position, 0.f, 100.f);
    S::ApplyRpgPose(kHost, kReplaySample, Pose(g_firstSeq, translated));
    const bool moved = At(S::RpgCopyForDrill(kHost, g_firstSeq), translated);
    for (size_t i = 0; i < added; ++i) Spend(i == 0 ? kRpg : kBolt, kHost, static_cast<uint16_t>(g_firstSeq + i), position);
    UE_LOGI("[RPG-HARDENING] copy admissions=%zu protected=%d moved=%d", added, alive, moved);
    if (added != kCap + 1) return Verdict::Invalid;
    return alive && moved ? Verdict::Pass : Verdict::Fail;
}

Verdict ReplayOrder(const FVector& position) {
    auto cue = Cue(kRpg, kHost, g_firstSeq, position);
    cue.flags = net::kShotCueRpgReplay;
    cue.rpgSample = kReplaySample;
    if (!S::Play(cue) || !At(S::RpgCopyForDrill(kHost, g_firstSeq), position)) return Verdict::Invalid;
    const FVector translated = Shifted(position, 0.f, 100.f);
    S::ApplyRpgPose(kHost, kReplaySample - 1, Pose(g_firstSeq, translated));
    const bool stale = At(S::RpgCopyForDrill(kHost, g_firstSeq), position);
    auto newer = cue;
    newer.rpgSample = kReplaySample + 1;
    newer.origin[1] = translated.Y;
    S::Play(newer);
    const bool replayMoved = At(S::RpgCopyForDrill(kHost, g_firstSeq), translated);
    S::Play(cue);
    const bool replayDidNotRewind = At(S::RpgCopyForDrill(kHost, g_firstSeq), translated);
    S::ApplyRpgPose(kHost, newer.rpgSample, Pose(g_firstSeq, position));
    const bool duplicate = At(S::RpgCopyForDrill(kHost, g_firstSeq), translated);
    S::ApplyRpgPose(kHost, newer.rpgSample + 1, Pose(g_firstSeq, position));
    const bool fresh = At(S::RpgCopyForDrill(kHost, g_firstSeq), position);
    cue.flags = net::kShotCueSpent;
    S::Play(cue);
    S::Play(newer);
    const bool stayedSpent = !S::RpgCopyForDrill(kHost, g_firstSeq);
    UE_LOGI("[RPG-HARDENING] replay=%u stale=%d replay_moved=%d no_rewind=%d duplicate=%d fresh=%d spent=%d",
            kReplaySample, stale, replayMoved, replayDidNotRewind, duplicate, fresh, stayedSpent);
    return stale && replayMoved && replayDidNotRewind && duplicate && fresh && stayedSpent ? Verdict::Pass : Verdict::Fail;
}

Verdict Recovery(const FVector& position) {
    g_failSpawnSeq = g_firstSeq;
    S::Play(Cue(kRpg, kHost, g_firstSeq, position));
    if (g_failSpawnSeq || S::RpgCopyForDrill(kHost, g_firstSeq)) return Verdict::Invalid;
    FVector translated = Shifted(position, 0.f, 100.f);
    S::ApplyRpgPose(kHost, kReplaySample, Pose(g_firstSeq, translated));
    void* copy = S::RpgCopyForDrill(kHost, g_firstSeq);
    const bool recovered = At(copy, translated);
    bool replaced = false;
    if (recovered) {
        Destroy(copy);
        if (S::RpgCopyForDrill(kHost, g_firstSeq)) return Verdict::Invalid;
        translated.Y += 100.f;
        S::ApplyRpgPose(kHost, kReplaySample + 1, Pose(g_firstSeq, translated));
        replaced = At(S::RpgCopyForDrill(kHost, g_firstSeq), translated);
    }
    Spend(kRpg, kHost, g_firstSeq, position);
    S::ApplyRpgPose(kHost, kReplaySample + 2, Pose(g_firstSeq, position));
    const bool terminal = !S::RpgCopyForDrill(kHost, g_firstSeq);
    UE_LOGI("[RPG-HARDENING] recovered_spawn=%d recovered_destroy=%d terminal=%d", recovered, replaced, terminal);
    return recovered && replaced && terminal ? Verdict::Pass : Verdict::Fail;
}

// The copy's flags drift on, then a pose's move fails once: the failed move re-checks the flags and moves again.
Verdict CopyFlags(const FVector& position) {
    if (!S::Play(Cue(kRpg, kHost, g_firstSeq, position))) return Verdict::Invalid;
    void* actor = S::RpgCopyForDrill(kHost, g_firstSeq);
    bool collision = false;
    if (!actor || !E::SetActorTickEnabled(actor, true) || !E::SetActorEnableCollision(actor, true) ||
        !E::SetActorSimulatePhysics(actor, true) || !E::IsActorTickEnabled(actor) ||
        !E::IsActorRootSimulatingPhysics(actor) || !D::ReadBool(actor, L"bActorEnableCollision", collision) || !collision)
        return Verdict::Invalid;
    const FVector translated = Shifted(position, 0.f, 100.f);
    g_failMoveSeq = g_firstSeq;
    g_failMoves = 1;
    S::ApplyRpgPose(kHost, kReplaySample, Pose(g_firstSeq, translated));
    const bool staged = g_failMoves == 0;
    g_failMoves = 0;
    const bool held = S::RpgCopyForDrill(kHost, g_firstSeq) == actor;
    const bool readable = held && D::ReadBool(actor, L"bActorEnableCollision", collision);
    const bool tick = held && E::IsActorTickEnabled(actor);
    const bool physics = held && E::IsActorRootSimulatingPhysics(actor);
    const bool moved = held && At(actor, translated);
    Spend(kRpg, kHost, g_firstSeq, position);
    UE_LOGI("[RPG-HARDENING] after a failed move held=%d tick=%d physics=%d collision=%d moved=%d", held, tick, physics,
            collision, moved);
    if (!staged || (held && !readable)) return Verdict::Invalid;
    return held && !tick && !physics && !collision && moved ? Verdict::Pass : Verdict::Fail;
}

// A pose whose copy will not move ends it; the next pose within the wait makes none, the first after it makes one.
Verdict Backoff(const FVector& position, uint64_t now) {
    const FVector translated = Shifted(position, 0.f, 100.f);
    if (g_run.step == 0) {
        if (!S::Play(Cue(kRpg, kHost, g_firstSeq, position)) || !S::RpgCopyForDrill(kHost, g_firstSeq))
            return Verdict::Invalid;
        g_failMoveSeq = g_firstSeq;
        g_failMoves = 2;
        S::ApplyRpgPose(kHost, kReplaySample, Pose(g_firstSeq, translated));
        const bool ended = !S::RpgCopyForDrill(kHost, g_firstSeq);
        const bool staged = g_failMoves == 0;
        g_failMoves = 0;
        S::ApplyRpgPose(kHost, kReplaySample + 1, Pose(g_firstSeq, translated));
        const bool waited = !S::RpgCopyForDrill(kHost, g_firstSeq);
        UE_LOGI("[RPG-HARDENING] failed move ended=%d next pose spawned=%d", ended, !waited);
        if (!staged || !ended) {
            Spend(kRpg, kHost, g_firstSeq, position);
            return Verdict::Invalid;
        }
        if (!waited) {
            Spend(kRpg, kHost, g_firstSeq, position);
            return Verdict::Fail;
        }
        g_run.step = 1;
        g_run.waitMs = now + 1100;
        return Verdict::Pending;
    }
    if (now < g_run.waitMs) return Verdict::Pending;
    S::ApplyRpgPose(kHost, kReplaySample + 2, Pose(g_firstSeq, translated));
    const bool again = At(S::RpgCopyForDrill(kHost, g_firstSeq), translated);
    Spend(kRpg, kHost, g_firstSeq, position);
    UE_LOGI("[RPG-HARDENING] after the wait spawned=%d", again);
    return again ? Verdict::Pass : Verdict::Fail;
}

// The real launcher's aim particle, as a watcher's eye reads it.
bool AimShows(void* launcher, const FVector& at) {
    void* comp = ue_wrap::rpg::AimParticle(launcher);
    bool active = false, shown = false, hidden = false;
    FVector p{};
    const bool read = comp && D::ReadBool(comp, L"bIsActive", active) && E::ReadComponentVisible(comp, shown) &&
                      E::ReadComponentHiddenInGame(comp, hidden) && E::TryGetComponentLocation(comp, p);
    UE_LOGI("[RPG-HARDENING] particle read=%d active=%d shown=%d hidden=%d at=%.1f,%.1f,%.1f", read, active, shown,
            hidden, p.X, p.Y, p.Z);
    return read && active && shown && !hidden && Distance(p, at) <= 1.f;
}

void* Launcher(const FVector& position) {
    void* launcher = Spawn(D::ResolveClass(kLauncherCls, kLauncherPath), position);
    if (!launcher) return nullptr;
    shots::rpg::PrepareHandMirror(0xFF, launcher);
    shots::rpg::ResetAimForDrill();
    return launcher;
}

void DropLauncher(void* launcher) {
    shots::rpg::WriteAimForDrill(launcher, false, nullptr);
    shots::rpg::ResetAimForDrill();
    Destroy(launcher);
}

// A shown laser's write fails once: the retry still carries the moved point.
Verdict AimDirty(const FVector& position) {
    void* launcher = Launcher(position);
    if (!launcher) return Verdict::Invalid;
    const FVector a = Shifted(position, 300.f, 0.f), b = Shifted(position, 0.f, 300.f);
    if (!shots::rpg::WriteAimForDrill(launcher, true, &a) || !AimShows(launcher, a)) {
        DropLauncher(launcher);
        return Verdict::Invalid;
    }
    g_failAimWrites = 1;
    const bool failed = !shots::rpg::WriteAimForDrill(launcher, true, &b);
    const bool staged = failed && g_failAimWrites == 0;
    g_failAimWrites = 0;
    const bool retried = shots::rpg::WriteAimForDrill(launcher, true, nullptr);
    const bool moved = AimShows(launcher, b);
    DropLauncher(launcher);
    UE_LOGI("[RPG-HARDENING] aim write failed=%d retried=%d moved=%d", failed, retried, moved);
    if (!staged) return Verdict::Invalid;
    return retried && moved ? Verdict::Pass : Verdict::Fail;
}

// The particle reads inactive after a hide, then hidden-in-game while shown: each write that shows it must make it show.
Verdict AimFlags(const FVector& position) {
    void* launcher = Launcher(position);
    void* comp = launcher ? ue_wrap::rpg::AimParticle(launcher) : nullptr;
    bool active = true;
    if (!comp || !shots::rpg::WriteAimForDrill(launcher, false, nullptr) || !D::WriteBool(comp, L"bIsActive", false) ||
        !D::ReadBool(comp, L"bIsActive", active) || active) {
        if (launcher) DropLauncher(launcher);
        return Verdict::Invalid;
    }
    const FVector a = Shifted(position, 300.f, 0.f), b = Shifted(position, 0.f, 300.f);
    const bool wroteA = shots::rpg::WriteAimForDrill(launcher, true, &a);
    const bool activated = wroteA && AimShows(launcher, a);
    const bool drifted = D::WriteBool(comp, L"bHiddenInGame", true);
    const bool wroteB = shots::rpg::WriteAimForDrill(launcher, true, &b);
    const bool unhidden = wroteB && AimShows(launcher, b);
    bool shown = true, hidden = false;
    const bool off = shots::rpg::WriteAimForDrill(launcher, false, nullptr) && E::ReadComponentVisible(comp, shown) &&
                     E::ReadComponentHiddenInGame(comp, hidden) && (!shown || hidden);
    DropLauncher(launcher);
    UE_LOGI("[RPG-HARDENING] aim activated=%d unhidden=%d off=%d", activated, unhidden, off);
    if (!drifted) return Verdict::Invalid;
    return activated && unhidden && off ? Verdict::Pass : Verdict::Fail;
}

// A rocket whose rotation does not read: the sampled pose faces the actor's forward, and a body's cue keeps the born
// origin and faces the aim. With the rotation read, the cue faces the rocket.
Verdict Rotation(const FVector& position) {
    void* rocket = Spawn(D::ResolveClass(kRocketCls, kRocketPath), position, FRotator{0.f, 90.f, 0.f});
    FVector at{};
    if (!rocket || !E::TryGetActorLocation(rocket, at)) {
        Destroy(rocket);
        return Verdict::Invalid;
    }
    const auto yawIs = [](float yaw, float want) { return std::abs(ue_wrap::NormalizeAxis(yaw - want)) <= .5f; };
    g_failRotationReads = 1;
    net::RpgRocketPose pose{};
    const bool packed = shots::rpg::PackRocketPoseForDrill(rocket, g_firstSeq, pose);
    const bool sampledStaged = g_failRotationReads == 0;
    const bool sampled = packed && yawIs(pose.rot[1], 90.f) && Distance(FVector{pose.pos[0], pose.pos[1], pose.pos[2]}, at) <= 1.f;
    const FVector aim{0.f, -1.f, 0.f};
    FVector origin{}, end{};
    g_failRotationReads = 1;
    const bool launched = shots::RpgLaunchForDrill(rocket, aim, origin, end);
    const bool launchStaged = g_failRotationReads == 0;
    g_failRotationReads = 0;
    const bool aimed = launched && Distance(origin, at) <= 1.f && yawIs(end.Y, -90.f);
    FVector origin2{}, end2{};
    const bool faced = shots::RpgLaunchForDrill(rocket, aim, origin2, end2) && yawIs(end2.Y, 90.f);
    Destroy(rocket);
    UE_LOGI("[RPG-HARDENING] rotation unread: sampled=%d yaw=%.2f launch kept=%d yaw=%.2f; read: yaw=%.2f", packed,
            pose.rot[1], launched, end.Y, end2.Y);
    if (!sampledStaged || !launchStaged) return Verdict::Invalid;
    return sampled && aimed && faced ? Verdict::Pass : Verdict::Fail;
}

// laser_reach, the client's half: it holds a launcher and sends its laser three ways, the true one 20 m along its view, one
// 150 m along it (past the look trace) and one 20 m behind it.
constexpr int kLaserSends = 45;
constexpr uint64_t kLaserEveryMs = 300;

Verdict LaserClient(net::Session& session, uint64_t now) {
    if (g_run.step == 0) {
        g_run.guarded = true;
        if (D::Guard(false) || !D::ResolveClass(kLauncherCls, kLauncherPath) ||
            !drill_hand::TakeIntoHandNow(L"fungun_rpg", kLauncherCls)) return Verdict::Invalid;
        g_run.step = 1;
        return Verdict::Pending;
    }
    if (now < g_run.waitMs) return Verdict::Pending;
    g_run.waitMs = now + kLaserEveryMs;
    if (g_run.sent >= kLaserSends) {
        drill_hand::TakeIntoHandNow(L"None", nullptr);
        return Verdict::Staged;
    }
    const FVector eye = E::GetCameraLocation();
    const FRotator view = E::GetCameraRotation();
    constexpr float kRad = 3.14159265358979f / 180.f;
    const FVector fwd{std::cos(view.Pitch * kRad) * std::cos(view.Yaw * kRad),
                      std::cos(view.Pitch * kRad) * std::sin(view.Yaw * kRad), std::sin(view.Pitch * kRad)};
    const float along[3] = {2000.f, 15000.f, -2000.f};
    const float d = along[g_run.sent % 3];
    net::RpgPoseBody pose{};
    pose.sample = static_cast<uint32_t>(++g_run.sent);
    pose.laserState = net::RpgLaser::On;
    pose.laser[0] = eye.X + fwd.X * d;
    pose.laser[1] = eye.Y + fwd.Y * d;
    pose.laser[2] = eye.Z + fwd.Z * d;
    coop::net::RpgWire::Send(session, 0, kHost, pose);
    return Verdict::Pending;
}

// laser_reach, the host's half: decided by the bound's own judgements of slot 1's points.
Verdict LaserHost() {
    if (g_run.forgedTaken || g_run.legitRefused) return Verdict::Fail;
    return g_run.legitTaken >= 1 && g_run.forgedRefused >= 2 ? Verdict::Pass : Verdict::Pending;
}

// A copy of the slot's old occupant ends when the slot is replaced, and its later poses make none.
Verdict Occupant(const FVector& position) {
    constexpr uint8_t slot = net::kMaxPeers - 1;
    if (roster_ledger::Occupied(slot) || players::Registry::Get().LocalPeerId() == slot) return Verdict::Invalid;
    if (!S::Play(Cue(kRpg, slot, g_firstSeq, position)) || !S::RpgCopyForDrill(slot, g_firstSeq)) {
        Spend(kRpg, slot, g_firstSeq, position);
        return Verdict::Invalid;
    }
    shots::rpg::OnSlotReplacedForDrill(slot);
    const bool retainedCopy = S::RpgCopyForDrill(slot, g_firstSeq) != nullptr;
    S::ApplyRpgPose(slot, kReplaySample, Pose(g_firstSeq, position));
    const bool oldPoseUsed = S::RpgCopyForDrill(slot, g_firstSeq) != nullptr;
    Spend(kRpg, slot, g_firstSeq, position);
    UE_LOGI("[RPG-HARDENING] old occupant copy=%d old pose used=%d", retainedCopy, oldPoseUsed);
    return !retainedCopy && !oldPoseUsed ? Verdict::Pass : Verdict::Fail;
}

Verdict RunArm(Fault fault, net::Session& session, const FVector& position, uint64_t now, bool host) {
    switch (fault) {
    case Fault::RegistryCapacity: return RegistryCapacity(position);
    case Fault::CopyCapacity: return CopyCapacity(position);
    case Fault::ReplayOrder: return ReplayOrder(position);
    case Fault::Recovery: return Recovery(position);
    case Fault::CopyFlags: return CopyFlags(position);
    case Fault::Backoff: return Backoff(position, now);
    case Fault::AimDirty: return AimDirty(position);
    case Fault::AimFlags: return AimFlags(position);
    case Fault::Rotation: return Rotation(position);
    case Fault::Malformed: return net::CheckRpgPacketForDrill();
    case Fault::Envelope: return shots::judge::CheckRpgFlightForDrill(false);
    case Fault::PoseStep: return shots::judge::CheckRpgFlightForDrill(true);
    case Fault::LaserReach: return host ? LaserHost() : LaserClient(session, now);
    case Fault::Occupant: return Occupant(position);
    default: return Verdict::Invalid;
    }
}

// The staged faults and hooks of the running arm, taken down.
void Disarm() {
    if (g_run.guarded) D::Unguard();
    g_run.guarded = false;
    ue_wrap::rpg::SkipActivateForDrill(false);
    net::SetRpgRotationCheckOffForDrill(false);
    g_current.store(static_cast<uint8_t>(Fault::Off));
    g_failSpawnSeq = 0;
    g_failMoves = g_failAimWrites = g_failRotationReads = 0;
}

bool g_over = false;                // the run is decided as far as this peer knows: no further arm runs
std::array<bool, kFaults> g_met{};  // HOST: the arms that gave the result the run wants

// Without the red every arm must pass, with it every arm must fail.
bool Wanted(Verdict verdict) { return verdict == (RedOn() ? Verdict::Fail : Verdict::Pass); }

// HOST: one judged arm, its own or the guest's. The first result the run does not want decides the run.
void Settle(Fault fault, Verdict verdict) {
    if (g_over) return;
    if (!Wanted(verdict)) {
        g_over = true;
        if (verdict == Verdict::Invalid) RV::Say(kTag, RV::Outcome::Invalid, "arm %s could not be measured", NameOf(fault));
        else if (RedOn()) RV::Say(kTag, RV::Outcome::Invalid, "arm %s passed under the red", NameOf(fault));
        else RV::Say(kTag, RV::Outcome::Fail, "arm %s failed", NameOf(fault));
        return;
    }
    g_met[static_cast<size_t>(fault)] = true;
    for (Fault listed : Listed())
        if (!g_met[static_cast<size_t>(listed)]) return;
    g_over = true;
    RV::Say(kTag, RedOn() ? RV::Outcome::Fail : RV::Outcome::Pass, "every arm %s (%zu)", RedOn() ? "failed" : "passed",
            Listed().size());
}

// HOST: the guest's results, in the order its arms fell.
void ReadGuest() {
    static uint32_t read = 0;
    while (read < DM::Count(DM::Tag::kRpgHard)) {
        const uint32_t token = DM::TokenAt(DM::Tag::kRpgHard, read++);
        const size_t fault = token >> 8;
        if (fault < kFaults) Settle(static_cast<Fault>(fault), static_cast<Verdict>(token & 0xFF));
    }
}

// HOST: the bound passed with arms no side has reported.
void SayOwed() {
    std::string owed;
    for (Fault listed : Listed()) {
        if (g_met[static_cast<size_t>(listed)]) continue;
        if (!owed.empty()) owed += ',';
        owed += NameOf(listed);
    }
    g_over = true;
    RV::Say(kTag, RV::Outcome::Invalid, "arms still owed after 180 s: %s", owed.c_str());
}

void Say(Verdict verdict, const char* name, bool host) {
    switch (verdict) {
    case Verdict::Pass: UE_LOGI("[RPG-HARDENING] PASS arm=%s", name); break;
    case Verdict::Fail: UE_LOGW("[RPG-HARDENING] FAIL arm=%s", name); break;
    case Verdict::Staged: UE_LOGI("[RPG-HARDENING] STAGED arm=%s role=%s (the host judges)", name, host ? "host" : "client"); break;
    default: UE_LOGW("[RPG-HARDENING] INVALID arm=%s", name); break;
    }
}

}  // namespace

bool Red(Fault fault) { return g_current.load(std::memory_order_relaxed) == static_cast<uint8_t>(fault) && RedOn(); }

bool FailSpawn(uint16_t seq) {
    if (!g_failSpawnSeq || g_failSpawnSeq != seq) return false;
    g_failSpawnSeq = 0;
    return true;
}

bool FailMove(uint16_t seq) {
    if (!g_failMoves || seq != g_failMoveSeq) return false;
    --g_failMoves;
    return true;
}

bool FailAimWrite() {
    if (!g_failAimWrites) return false;
    --g_failAimWrites;
    return true;
}

bool FailRotationRead() {
    if (!g_failRotationReads) return false;
    --g_failRotationReads;
    return true;
}

void OnLaserJudged(int slot, const float (&laser)[3], bool accepted) {
    if (g_current.load() != static_cast<uint8_t>(Fault::LaserReach) || slot != kShooter) return;
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(slot);
    FVector eye{};
    if (!rp.valid() || !rp.TryGetEyePosition(eye)) return;
    // The staged kinds by their geometry: the true point lies 20 m along the view, the others 150 m along it or behind it.
    const FVector at{laser[0], laser[1], laser[2]};
    const bool legit = Distance(at, eye) < 5000.f &&
                       coop::hit_judge::FacingCosine(rp.GetLatestAimDirection(), eye, at) > 0.9f;
    UE_LOGI("[RPG-HARDENING] laser judged legit=%d accepted=%d distance=%.0f", legit, accepted, Distance(at, eye));
    if (legit && accepted) ++g_run.legitTaken;
    else if (legit) g_run.legitRefused = true;
    else if (accepted) g_run.forgedTaken = true;
    else ++g_run.forgedRefused;
}

void Tick(net::Session& session) {
    const auto& arms = Listed();
    static size_t next = 0;
    static uint64_t ownOverMs = 0;  // HOST: when its own last arm was over
    static uint64_t awayMs = 0;     // HOST: since when the guest has not been world-ready, with arms still to run
    if (arms.empty() || !session.running()) return;
    const bool host = session.role() == net::Role::Host;
    if (host) {
        DM::Enable();
        ReadGuest();
    }
    if (g_over) {
        if (g_current.load() != static_cast<uint8_t>(Fault::Off)) Disarm();  // the verdict fell during an arm
        return;
    }
    if (next == arms.size()) {
        if (!host) return;
        const uint64_t now = net::NowMs();
        if (!ownOverMs) ownOverMs = now;
        else if (now - ownOverMs > kOwedBoundMs) SayOwed();
        return;
    }
    if (host ? !session.IsSlotWorldReady(kShooter) : !net_pump::IsWorldSettled()) {
        // HOST: a guest gone after the arms began leaves them unrun, the running one too.
        if (!host || (!next && g_current.load() == static_cast<uint8_t>(Fault::Off))) return;
        const uint64_t now = net::NowMs();
        if (!awayMs) {
            awayMs = now;
        } else if (now - awayMs > kBoundMs) {
            g_over = true;
            RV::Say(kTag, RV::Outcome::Invalid, "the guest was not world-ready for 60 s with arm %s to run",
                    NameOf(arms[next]));
        }
        return;
    }
    awayMs = 0;
    const Fault fault = arms[next];
    if (fault != Fault::LaserReach && OnHost(fault) != host) {
        ++next;
        return;
    }
    FVector position{};
    if (!E::TryGetActorLocation(players::Registry::Get().Local(), position)) return;
    position.Z += 2000.f;
    const uint64_t now = net::NowMs();
    if (g_current.load() == static_cast<uint8_t>(Fault::Off)) {
        g_run = Run{};
        g_run.startMs = now;
        g_firstSeq = static_cast<uint16_t>(1000 + 100 * next);
        g_current.store(static_cast<uint8_t>(fault));
        ue_wrap::rpg::SkipActivateForDrill(fault == Fault::AimFlags && RedOn());  // [dev] the aim_flags red
        net::SetRpgRotationCheckOffForDrill(fault == Fault::Malformed && RedOn());  // [dev] the malformed red
    }
    Verdict verdict = RunArm(fault, session, position, now, host);
    if (verdict == Verdict::Pending && now - g_run.startMs < kBoundMs) return;
    if (verdict == Verdict::Pending) verdict = Verdict::Invalid;
    Disarm();
    Say(verdict, NameOf(fault), host);
    ++next;
    if (verdict == Verdict::Staged) return;  // laser_reach's guest half: the host judges the arm
    if (host) return Settle(fault, verdict);
    DM::Send(session, DM::Tag::kRpgHard, (static_cast<uint32_t>(fault) << 8) | static_cast<uint32_t>(verdict));
    g_over = !Wanted(verdict);
}

}  // namespace coop::dev::rpg_hardening_drill
