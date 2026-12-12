// The gun owns the aim particle and the firing peer owns its simulated rockets. Host judgement gates display only.
#include "coop/shots/rpg_sync.h"
#include "coop/dev/rpg_guidance_drill.h"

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
using ue_wrap::FVector;

constexpr uint64_t kAimLeaseMs = 1000;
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
    static uint32_t count = 0;
    if (++count == 1 || count % 100 == 0) UE_LOGW("rpg: could not sample %s (#%u)", field, count);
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

void WriteAim(int slot, Aim& aim, uint64_t now) {
    void* mirror = hand_item::MirrorActorForSlot(static_cast<uint8_t>(slot));
    const bool show = now < aim.untilMs && Gun::IsLauncher(mirror);
    if (!aim.mirror.Is(mirror)) {
        if (void* old = aim.mirror.Get(); old && aim.shown) Gun::SetAimPoint(old, false, {});
        aim.mirror.Reset();
        aim.shown = false;
        if (show) {
            aim.mirror.Set(mirror);
            aim.dirty = true;
        }
    }
    if (show == aim.shown && (!show || !aim.dirty)) return;
    aim.dirty = false;
    if (Gun::SetAimPoint(mirror, show, aim.point)) {
        aim.shown = show;
        if (dev::rpg_guidance_drill::Measuring())
            dev::rpg_guidance_drill::ObserveAim(mirror, show, aim.point);
    } else
        ReportReadFailure("mirrored aim particle");
}

void ClearShooter(int slot) {
    Aim& aim = g_aim[slot];
    if (void* mirror = aim.mirror.Get(); mirror && aim.shown) Gun::SetAimPoint(mirror, false, {});
    aim = Aim{};
    show::OnRpgShooterLeft(slot);
}

void OnSlotReplaced(int slot, const roster_ledger::Row& old, const roster_ledger::Row&) {
    if (!old.occupied()) return;
    ClearShooter(slot);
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
        if (judge::PrepareRpgPose(static_cast<uint8_t>(shooter), pose.rockets[i], now, viewers))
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

void SampleRocket(void* actor, uint16_t seq, void* context) {
    auto& frame = *static_cast<OwnFlight*>(context);
    FVector pos{};
    ue_wrap::FRotator rot{};
    if (!Gun::ReadRocketPose(actor, pos, rot) || !PointFinite(pos) ||
        !std::isfinite(rot.Pitch) || !std::isfinite(rot.Yaw) || !std::isfinite(rot.Roll)) {
        ReportReadFailure("rocket transform");
        return;
    }
    net::RpgPoseBody& pose = frame.poses[frame.n++ / net::kRpgPoseRowsPerGroup];
    net::RpgRocketPose& rocket = pose.rockets[pose.count++];
    rocket.shotSeq = seq;
    SetPoint(rocket.pos, pos);
    rocket.rot[0] = ue_wrap::NormalizeAxis(rot.Pitch);
    rocket.rot[1] = ue_wrap::NormalizeAxis(rot.Yaw);
    rocket.rot[2] = ue_wrap::NormalizeAxis(rot.Roll);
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
        if (!aim.untilMs && !aim.shown) continue;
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

}  // namespace coop::shots::rpg
