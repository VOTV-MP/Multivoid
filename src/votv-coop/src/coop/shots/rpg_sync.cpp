// The gun owns the aim particle and the firing peer owns its simulated rockets. Host judgement gates display only.
#include "coop/shots/rpg_sync.h"
#include "coop/dev/rpg_guidance_drill.h"
#include "coop/dev/rpg_hardening_drill.h"
#include "shot_view.h"

#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/net_pump.h"
#include "coop/shots/shot_cue.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_outbox.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_show.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/rpg.h"
#include "ue_wrap/engine/engine.h"

#include <array>
#include <cmath>

namespace coop::shots::rpg {
namespace {

namespace E = ue_wrap::engine;
namespace Gun = ue_wrap::rpg;
using coop::players::SlotMask;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr uint64_t kAimLeaseMs = 1000;
constexpr uint64_t kWarningIntervalMs = 5000;
constexpr int kHostSlot = 0;
static_assert(registry::kCap <= net::kRpgPoseGroups * net::kRpgPoseRowsPerGroup);

struct Aim {
    uint64_t untilMs = 0;
    FVector point;
    ue_wrap::CachedObjRef mirror;
    bool shown = false;
    bool dirty = false;
};

std::array<Aim, net::kMaxPeers> g_aim;
std::array<uint32_t, net::kMaxPeers> g_viewerWorld{1};
uint32_t g_nextViewerWorld = 1;
uint32_t g_sample = 0;
uint64_t g_nextSampleMs = 0;
uint64_t g_sendOffUntil = 0;
bool g_ownAim = false;

void ReportReadFailure(const char* field) {
    static uint64_t nextWarningMs = 0;
    const uint64_t now = net::NowMs();
    if (now < nextWarningMs) return;
    UE_LOGW("rpg: could not sample %s", field);
    nextWarningMs = now + kWarningIntervalMs;
}

bool PointFinite(const FVector& p) {
    return std::isfinite(p.X) && std::isfinite(p.Y) && std::isfinite(p.Z);
}

FVector Point(const float (&p)[3]) { return {p[0], p[1], p[2]}; }

void SetPoint(float (&out)[3], const FVector& p) {
    out[0] = p.X;
    out[1] = p.Y;
    out[2] = p.Z;
}

bool HandIsRpg(int slot) {
    return hand_item::HeldClassIsA(static_cast<uint8_t>(slot), FindRow(kRpgRow)->heldClass);
}

using AimWriter = bool (*)(void*, bool, const FVector*);

bool WriteAimState(void* mirror, Aim& aim, bool show, AimWriter write,
                   bool clearBeforeWrite = false, bool skipCleanWrite = false) {
    const bool changed = show != aim.shown || aim.dirty;
    if (skipCleanWrite && !changed) return true;
    const FVector* point = show && changed ? &aim.point : nullptr;
    if (clearBeforeWrite) aim.dirty = false;
    if (!write(mirror, show, point)) return false;
    aim.shown = show;
    aim.dirty = false;
    return true;
}

void WriteAim(int slot, Aim& aim, uint64_t now) {
    void* mirror = hand_item::MirrorActorForSlot(static_cast<uint8_t>(slot));
    if (!aim.mirror.Is(mirror)) {
        if (void* old = aim.mirror.Get(); old && !Gun::SetAimPoint(old, false)) {
            static uint64_t nextWarningMs = 0;
            if (now >= nextWarningMs) {
                UE_LOGW("rpg: could not hide previous mirrored aim particle slot=%d", slot);
                nextWarningMs = now + kWarningIntervalMs;
            }
            return;
        }
        aim.mirror.Reset();
        aim.shown = false;
        if (!Gun::IsLauncher(mirror)) return;
        aim.mirror.Set(mirror);
        aim.dirty = true;
    }
    const bool show = now < aim.untilMs;
    const bool changed = show != aim.shown || aim.dirty;
    if (!WriteAimState(mirror, aim, show, &Gun::SetAimPoint)) return ReportReadFailure("mirrored aim particle");
    if (changed && dev::rpg_guidance_drill::Measuring())
        dev::rpg_guidance_drill::ObserveAim(mirror, show, aim.point);
}

void ClearShooter(int slot) {
    Aim& aim = g_aim[slot];
    if (void* mirror = aim.mirror.Get(); mirror && !Gun::SetAimPoint(mirror, false))
        ReportReadFailure("departed mirrored aim particle");
    aim = Aim{};
    show::OnRpgShooterLeft(slot);
}

void OnSlotReplaced(int slot, const roster_ledger::Row& old, const roster_ledger::Row&) {
    if (!old.occupied()) return;
    if (!dev::rpg_hardening_drill::Red(dev::rpg_hardening_drill::Fault::Occupant)) ClearShooter(slot);
    if (slot != kHostSlot) g_viewerWorld[slot] = 0;
}

SlotMask Viewers(net::Session& session, int shooter) {
    SlotMask viewers;
    if (shooter != kHostSlot) viewers.Set(kHostSlot);
    for (int slot = 1; slot < net::kMaxPeers; ++slot) {
        if (slot == shooter || !session.IsSlotWorldReady(slot)) continue;
        viewers.Set(slot);
    }
    return viewers;
}

void Relay(net::Session& session, int shooter, const net::RpgPoseBody& body, SlotMask viewers) {
    viewers.ForEach([&](int viewer) {
        if (viewer != kHostSlot) session.SendRpgPose(shooter, viewer, body);
    });
}

void Apply(int shooter, const net::RpgPoseBody& pose, uint64_t now) {
    if (pose.group == 0 && pose.laserState != net::RpgLaser::Unavailable) {
        Aim& aim = g_aim[shooter];
        const bool visible = pose.laserState == net::RpgLaser::On;
        aim.point = visible ? Point(pose.laser) : FVector{};
        aim.untilMs = visible ? now + kAimLeaseMs : 0;
        aim.dirty = true;
    }
    for (int i = 0; i < pose.count; ++i)
        show::ApplyRpgPose(static_cast<uint8_t>(shooter), pose.sample, pose.rockets[i]);
}

void JudgeAndRelay(net::Session& session, int shooter, net::RpgPoseBody& pose, uint64_t now) {
    const SlotMask viewers = Viewers(session, shooter);
    if (shooter != kHostSlot && pose.group == 0 && !HandIsRpg(shooter)) pose.laserState = net::RpgLaser::Off;
    int accepted = 0;
    for (int i = 0; i < pose.count; ++i) {
        if (judge::PrepareRpgPose(static_cast<uint8_t>(shooter), pose.sample, pose.rockets[i], now, viewers))
            pose.rockets[accepted++] = pose.rockets[i];
    }
    pose.count = static_cast<uint8_t>(accepted);
    if (viewers.Has(kHostSlot)) Apply(shooter, pose, now);
    Relay(session, shooter, pose, viewers);
}

struct OwnFlight {
    net::RpgPoseBody poses[net::kRpgPoseGroups]{};
    int n = 0;
};

using DirectionReader = FVector (*)(void*);

bool PackRocketPose(net::RpgRocketPose& rocket, uint16_t seq, Gun::RocketPoseRead read,
                    const FVector& pos, FRotator rot, void* actor, DirectionReader readDirection,
                    bool dropPartial = false) {
    if (read == Gun::RocketPoseRead::Unavailable || !PointFinite(pos)) return false;
    if (read == Gun::RocketPoseRead::PositionOnly || !std::isfinite(rot.Pitch) ||
        !std::isfinite(rot.Yaw) || !std::isfinite(rot.Roll)) {
        if (dropPartial) return false;
        const FVector direction = readDirection(actor);
        const float length = std::hypot(direction.X, direction.Y, direction.Z);
        if (!std::isfinite(length) || length == 0.f) return false;
        rot = FacingOf(FVector{direction.X / length, direction.Y / length, direction.Z / length});
    }
    rocket.shotSeq = seq;
    SetPoint(rocket.pos, pos);
    rocket.rot[0] = ue_wrap::NormalizeAxis(rot.Pitch);
    rocket.rot[1] = ue_wrap::NormalizeAxis(rot.Yaw);
    rocket.rot[2] = ue_wrap::NormalizeAxis(rot.Roll);
    return true;
}

void SampleRocket(void* actor, uint16_t seq, void* context) {
    FVector pos{};
    FRotator rot{};
    net::RpgRocketPose rocket{};
    const auto read = Gun::ReadRocketPose(actor, pos, rot);
    if (!PackRocketPose(rocket, seq, read, pos, rot, actor, &E::GetActorForwardVector))
        return ReportReadFailure("rocket transform");
    auto& frame = *static_cast<OwnFlight*>(context);
    net::RpgPoseBody& pose = frame.poses[frame.n++ / net::kRpgPoseRowsPerGroup];
    pose.rockets[pose.count++] = rocket;
}

void SampleOwn(net::Session& session, uint64_t now) {
    if (now < g_nextSampleMs) return;
    g_nextSampleMs = now + static_cast<uint64_t>(session.RpgSampleIntervalMs());
    const bool host = session.role() == net::Role::Host;
    if (registry::WatchingRpgs()) {
        uint16_t retired[registry::kCap];
        const size_t n = registry::TakeRetiredRpgs(retired, registry::kCap);
        for (size_t i = 0; i < n; ++i) {
            if (host) cue::SendSpent(kHostSlot, retired[i]);
            else outbox::QueueRetire(retired[i]);
        }
    }
    if (!session.AnyWorldReadyPeer()) return;

    OwnFlight frame;
    registry::VisitFlyingRpgs(&SampleRocket, &frame);
    bool visible = false;
    FVector point{};
    void* launcher = hand_item::LocalHandActor();
    const bool aimRead = !Gun::IsLauncher(launcher) || (Gun::ReadAimPoint(launcher, visible, point) && PointFinite(point));
    if (!aimRead) {
        ReportReadFailure("aim particle");
    } else {
        if (g_ownAim && !visible) g_sendOffUntil = now + kAimLeaseMs;
        g_ownAim = visible;
    }
    if ((!aimRead || !visible) && frame.n == 0 && now >= g_sendOffUntil) return;

    net::RpgPoseBody& first = frame.poses[0];
    first.laserState = !aimRead ? net::RpgLaser::Unavailable : visible ? net::RpgLaser::On : net::RpgLaser::Off;
    if (first.laserState == net::RpgLaser::On) SetPoint(first.laser, point);
    ++g_sample;
    for (int group = 0; group < net::kRpgPoseGroups; ++group) {
        net::RpgPoseBody& pose = frame.poses[group];
        if (group != 0 && pose.count == 0) break;
        pose.group = static_cast<uint8_t>(group);
        pose.sample = g_sample;
        if (dev::rpg_guidance_drill::Measuring()) dev::rpg_guidance_drill::OwnSample(pose);
        if (host) JudgeAndRelay(session, kHostSlot, pose, now);
        else session.SendRpgPose(0, kHostSlot, pose);
    }
}

}  // namespace

void Install() {
    static const bool subscribed = [] {
        roster_ledger::SubscribeSlotReplaced(&OnSlotReplaced);
        return true;
    }();
    (void)subscribed;
}

void Tick(net::Session& session) {
    const bool host = session.role() == net::Role::Host;
    if (!host && !coop::net_pump::IsWorldSettled()) return;
    const uint64_t now = net::NowMs();
    SampleOwn(session, now);
    const int self = players::Registry::Get().LocalPeerId();
    for (int slot = 0; slot < net::kMaxPeers; ++slot) {
        if (slot == self || !roster_ledger::Occupied(slot)) continue;
        if (host && !session.IsSlotWorldReady(slot)) continue;
        for (int group = 0; group < net::kRpgPoseGroups; ++group) {
            net::RpgPoseBody pose{};
            if (!session.TakeRpgPose(slot, group, pose)) continue;
            if (host) JudgeAndRelay(session, slot, pose, now);
            else Apply(slot, pose, now);
        }
        Aim& aim = g_aim[slot];
        if (!aim.untilMs && !aim.mirror.Raw() && !aim.dirty) continue;
        if (now >= aim.untilMs) aim.untilMs = 0;
        WriteAim(slot, aim, now);
    }
}

void OnPeerWorldReady(int slot) {
    if (++g_nextViewerWorld == 0) ++g_nextViewerWorld;
    g_viewerWorld[slot] = g_nextViewerWorld;
}

uint32_t ViewerWorld(int slot) { return g_viewerWorld[slot]; }

void PrepareHandMirror(void* launcher) {
    if (!Gun::IsLauncher(launcher)) return;
    if (!E::SetActorTickEnabled(launcher, false) || !Gun::PrepareAimPointMirror(launcher))
        ReportReadFailure("RPG hand mirror setup");
}

void OnWorldChange(bool disconnecting) {
    if (disconnecting) {
        for (int slot = 0; slot < net::kMaxPeers; ++slot) ClearShooter(slot);
        g_viewerWorld = {1};
    }
    g_aim = {};
    g_nextSampleMs = 0;
    g_sendOffUntil = 0;
    g_ownAim = false;
}

bool DrillAim(bool redDirty, bool redFlags) {
    struct Particle {
        FVector position{};
        bool visible = true;
        bool hidden = false;
        bool failMove = true;
    } particle;
    const AimWriter write = [](void* mirror, bool show, const FVector* point) {
        auto& state = *static_cast<Particle*>(mirror);
        if (point) {
            if (state.failMove) {
                state.failMove = false;
                return false;
            }
            state.position = *point;
        }
        state.visible = show;
        state.hidden = !show;
        return true;
    };
    Aim aim;
    aim.shown = true;
    aim.dirty = true;
    aim.point = {123.f, 456.f, 789.f};
    if (WriteAimState(&particle, aim, true, write, redDirty, redFlags)) return false;
    if (!WriteAimState(&particle, aim, true, write, redDirty, redFlags) || aim.dirty ||
        particle.position.X != aim.point.X || particle.position.Y != aim.point.Y ||
        particle.position.Z != aim.point.Z) return false;
    particle.visible = false;
    if (!WriteAimState(&particle, aim, true, write, redDirty, redFlags) || !particle.visible) return false;
    particle.hidden = true;
    return WriteAimState(&particle, aim, true, write, redDirty, redFlags) && !particle.hidden;
}

bool DrillRocketRotation(bool red) {
    net::RpgRocketPose pose{};
    const FVector position{123.f, 456.f, 789.f};
    const DirectionReader direction = [](void*) { return FVector{0.f, 1.f, 0.f}; };
    return PackRocketPose(pose, 42, Gun::RocketPoseRead::PositionOnly, position, {}, nullptr, direction, red) &&
           pose.shotSeq == 42 && pose.pos[0] == position.X && pose.pos[1] == position.Y && pose.pos[2] == position.Z &&
           pose.rot[0] == 0.f && std::abs(pose.rot[1] - 90.f) < .01f && pose.rot[2] == 0.f;
}

}  // namespace coop::shots::rpg
